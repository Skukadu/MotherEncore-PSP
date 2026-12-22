#include "audio.h"

#include <math.h>
#include <pspaudio.h>
#include <pspkernel.h>
#include <pspmp3.h>
#include <psputility.h>
#include <stdio.h>
#include <string.h>

#define SFX_MIX_SAMPLES 512
#define SFX_VOICES_MAX  8
#define SFX_SAMPLE_RATE 44100
#define PCMQ_SIZE       8
#define PCMQ_MASK       (PCMQ_SIZE - 1u)

typedef struct {
    const s16 *pcm;
    int length_samples;
} SfxClip;

typedef struct {
    const s16 *pcm;
    int length;
    int pos;
    int active;
} SfxVoice;

static s16 g_sfx_psi_pcm[13230];
static s16 g_sfx_door_open_fb[4410];
static s16 g_sfx_door_close_fb[4410];
static s16 g_sfx_stairs_fb[4410];
static SfxClip g_clips[SFX_COUNT];
static SfxClip g_step_clips[SURF_COUNT];

static SfxVoice g_voices[SFX_VOICES_MAX];
static volatile u32 g_pending_sfx_mask = 0;

/* Single-producer / single-consumer queue for dynamic PCM clips (e.g. dialogue soundeffects) */
static const s16 *g_pcmq_pcm[PCMQ_SIZE];
static int g_pcmq_len[PCMQ_SIZE];
static volatile u32 g_pcmq_head = 0;
static volatile u32 g_pcmq_tail = 0;

static volatile int g_step_want_active = 0;
static volatile int g_step_want_surf = SURF_GRASS;
static int g_step_cur_surf = -1;
static int g_step_pos = 0;

static s16 __attribute__((aligned(64))) g_sfx_mix_buf[2][SFX_MIX_SAMPLES * 2];
static int g_sfx_ch = -1;
static SceUID g_sfx_thid = -1;
static volatile int g_sfx_stop = 0;

static u8 __attribute__((aligned(64))) g_mp3_buf[16 * 1024];
static u8 __attribute__((aligned(64))) g_mp3_pcm_buf[16 * 1152];
static char g_bgm_candidates[4][256];
static int g_bgm_candidate_count = 0;
static char g_bgm_status[32] = "NONE";
static char g_cur_bgm_name[64] = "";
static SceUID g_mp3_thid = -1;
static volatile int g_mp3_stop = 0;
static volatile int g_bgm_active = 0;
static volatile int g_bgm_paused = 0;
static int g_avcodec_loaded = 0;
static int g_mp3mod_loaded = 0;

static volatile int g_vol_master = 10;
static volatile int g_vol_music = 10;
static volatile int g_vol_sfx = 10;
static volatile int g_bgm_muffle = 0;

static float vol_grade_to_gain(int g) {
    if (g <= 0) return 0.0f;
    if (g >= 10) return 1.0f;
    float r = (float)(g + 1) / 11.0f;
    return r * r;
}

static int calc_sfx_hw_vol(void) {
    float g = vol_grade_to_gain(g_vol_master) * vol_grade_to_gain(g_vol_sfx);
    int v = (int)lroundf(g * (float)PSP_AUDIO_VOLUME_MAX);
    if (v < 0) v = 0;
    if (v > PSP_AUDIO_VOLUME_MAX) v = PSP_AUDIO_VOLUME_MAX;
    return v;
}

static int calc_bgm_hw_vol(void) {
    float muf = (g_bgm_muffle == 1) ? 0.45f : ((g_bgm_muffle >= 2) ? 0.35f : 1.0f);
    float g = vol_grade_to_gain(g_vol_master) * vol_grade_to_gain(g_vol_music) * muf;
    int v = (int)lroundf(g * (float)PSP_AUDIO_VOLUME_MAX);
    if (v < 0) v = 0;
    if (v > PSP_AUDIO_VOLUME_MAX) v = PSP_AUDIO_VOLUME_MAX;
    return v;
}

static void build_test_sfx(void) {
    const float pi2 = 6.2831853f;
    for (int i = 0; i < (int)(sizeof(g_sfx_psi_pcm) / sizeof(s16)); ++i) {
        float t = (float)i / (float)SFX_SAMPLE_RATE;
        float frac = (float)i / 13230.0f;
        float freq = 320.0f + 960.0f * frac + 90.0f * sinf(pi2 * 24.0f * t);
        float env = 1.0f - frac;
        g_sfx_psi_pcm[i] = (s16)(sinf(pi2 * freq * t) * env * 9000.0f);
    }
    for (int i = 0; i < 4410; ++i) {
        float t = (float)i / (float)SFX_SAMPLE_RATE;
        float env = 1.0f - ((float)i / 4410.0f);
        g_sfx_door_open_fb[i] = (s16)(sinf(pi2 * (260.0f + 220.0f * (1.0f - env)) * t) * env * 5000.0f);
        g_sfx_door_close_fb[i] = (s16)(sinf(pi2 * (240.0f - 120.0f * (1.0f - env)) * t) * env * 5000.0f);
        g_sfx_stairs_fb[i] = (s16)(sinf(pi2 * 360.0f * t) * env * 4000.0f);
    }

    memset(g_clips, 0, sizeof(g_clips));
    g_clips[SFX_PSI].pcm = g_sfx_psi_pcm;
    g_clips[SFX_PSI].length_samples = 13230;
    g_clips[SFX_DOOR_OPEN].pcm = g_sfx_door_open_fb;
    g_clips[SFX_DOOR_OPEN].length_samples = 4410;
    g_clips[SFX_DOOR_CLOSE].pcm = g_sfx_door_close_fb;
    g_clips[SFX_DOOR_CLOSE].length_samples = 4410;
    g_clips[SFX_STAIRS_UP].pcm = g_sfx_stairs_fb;
    g_clips[SFX_STAIRS_UP].length_samples = 4410;
    g_clips[SFX_STAIRS_DOWN].pcm = g_sfx_stairs_fb;
    g_clips[SFX_STAIRS_DOWN].length_samples = 4410;

    memset(g_step_clips, 0, sizeof(g_step_clips));
}

static void spawn_voice(const s16 *pcm, int length_samples) {
    if (pcm == NULL || length_samples <= 0) {
        return;
    }
    for (int v = 0; v < SFX_VOICES_MAX; ++v) {
        if (!g_voices[v].active) {
            g_voices[v].pcm = pcm;
            g_voices[v].length = length_samples;
            g_voices[v].pos = 0;
            g_voices[v].active = 1;
            return;
        }
    }
}

static int sfx_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    int buf_idx = 0;

    while (!g_sfx_stop) {
        u32 mask = g_pending_sfx_mask;
        if (mask != 0) {
            g_pending_sfx_mask = 0;
            for (int id = 0; id < SFX_COUNT; ++id) {
                if (mask & (1u << (unsigned int)id)) {
                    spawn_voice(g_clips[id].pcm, g_clips[id].length_samples);
                }
            }
        }

        while (g_pcmq_tail != g_pcmq_head) {
            u32 tail = g_pcmq_tail;
            const s16 *pcm = g_pcmq_pcm[tail];
            int len = g_pcmq_len[tail];
            __asm__ volatile("" ::: "memory");
            g_pcmq_tail = (tail + 1u) & PCMQ_MASK;
            spawn_voice(pcm, len);
        }

        int step_active = g_step_want_active;
        int step_surf = g_step_want_surf;
        if (step_surf < 0 || step_surf >= SURF_COUNT) {
            step_active = 0;
        }
        const s16 *step_pcm = NULL;
        int step_len = 0;
        if (step_active) {
            step_pcm = g_step_clips[step_surf].pcm;
            step_len = g_step_clips[step_surf].length_samples;
            if (step_pcm == NULL || step_len <= 0) {
                step_active = 0;
            } else if (step_surf != g_step_cur_surf) {
                if (g_step_cur_surf < 0 || g_step_pos >= step_len) {
                    g_step_pos = 0;
                }
                g_step_cur_surf = step_surf;
            }
        } else {
            g_step_cur_surf = -1;
            g_step_pos = 0;
        }

        s16 *out = g_sfx_mix_buf[buf_idx];
        for (int i = 0; i < SFX_MIX_SAMPLES; ++i) {
            s32 acc = 0;
            for (int v = 0; v < SFX_VOICES_MAX; ++v) {
                if (g_voices[v].active) {
                    acc += g_voices[v].pcm[g_voices[v].pos++];
                    if (g_voices[v].pos >= g_voices[v].length) {
                        g_voices[v].active = 0;
                    }
                }
            }
            if (step_active) {
                acc += ((s32)step_pcm[g_step_pos++] * 3) >> 2;
                if (g_step_pos >= step_len) {
                    g_step_pos = 0;
                }
            }
            if (acc > 32767) acc = 32767;
            if (acc < -32768) acc = -32768;
            out[i * 2 + 0] = (s16)acc;
            out[i * 2 + 1] = (s16)acc;
        }

        int sv = calc_sfx_hw_vol();
        sceAudioOutputPannedBlocking(g_sfx_ch, sv, sv, out);
        buf_idx ^= 1;
    }
    return 0;
}

static int parse_mp3_frame_size(const u8 *h) {
    static const int br_mpeg1_l3[16] = {
        0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0
    };
    static const int br_mpeg2_l3[16] = {
        0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0
    };
    static const int sr_table[4][3] = {
        {11025, 12000,  8000},
        {    0,     0,     0},
        {22050, 24000, 16000},
        {44100, 48000, 32000}
    };

    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return 0;
    int ver   = (h[1] >> 3) & 3;
    int layer = (h[1] >> 1) & 3;
    int br_i  = (h[2] >> 4) & 0xF;
    int sr_i  = (h[2] >> 2) & 3;
    int pad   = (h[2] >> 1) & 1;

    if (ver == 1 || layer != 1 || br_i == 0 || br_i == 15 || sr_i == 3) {
        return 0;
    }
    int sr = sr_table[ver][sr_i];
    int br = (ver == 3) ? br_mpeg1_l3[br_i] : br_mpeg2_l3[br_i];
    if (sr <= 0 || br <= 0) {
        return 0;
    }
    int coef = (ver == 3) ? 144 : 72;
    return (coef * (br * 1000)) / sr + pad;
}

static SceOff find_mp3_frame_start(SceUID fd, SceOff file_size) {
    u8 hdr[10];
    SceOff start = 0;

    sceIoLseek32(fd, 0, PSP_SEEK_SET);
    if (sceIoRead(fd, hdr, 10) == 10 && hdr[0] == 'I' && hdr[1] == 'D' && hdr[2] == '3') {
        start = 10 + (((SceOff)(hdr[6] & 0x7F) << 21) |
                      ((SceOff)(hdr[7] & 0x7F) << 14) |
                      ((SceOff)(hdr[8] & 0x7F) << 7)  |
                      (SceOff)(hdr[9] & 0x7F));
        if (hdr[5] & 0x10) {
            start += 10;
        }
    }

    u8 buf[2048];
    for (int chunk = 0; chunk < 32; ++chunk) {
        SceOff base = start + (SceOff)chunk * 2044;
        if (base >= file_size) break;
        sceIoLseek32(fd, (int)base, PSP_SEEK_SET);
        int n = sceIoRead(fd, buf, sizeof(buf));
        if (n < 4) break;

        for (int i = 0; i + 4 <= n; ++i) {
            int fsize = parse_mp3_frame_size(&buf[i]);
            if (fsize > 0) {
                SceOff cand = base + i;
                SceOff next_pos = cand + fsize;
                if (next_pos + 4 <= file_size) {
                    if (i + fsize + 4 <= n) {
                        if (parse_mp3_frame_size(&buf[i + fsize]) > 0) return cand;
                    } else {
                        u8 next_hdr[4];
                        sceIoLseek32(fd, (int)next_pos, PSP_SEEK_SET);
                        if (sceIoRead(fd, next_hdr, 4) == 4 && parse_mp3_frame_size(next_hdr) > 0) {
                            return cand;
                        }
                    }
                } else {
                    return cand;
                }
            }
        }
    }
    return start;
}

static int mp3_fill_stream(SceUID fd, SceInt32 handle) {
    SceUChar8 *dst = NULL;
    SceInt32 to_write = 0;
    SceInt32 src_pos = 0;

    if (sceMp3GetInfoToAddStreamData(handle, &dst, &to_write, &src_pos) < 0) return 0;
    if (to_write <= 0 || dst == NULL) return 0;
    if (sceIoLseek32(fd, (int)src_pos, PSP_SEEK_SET) < 0) return 0;
    int nread = sceIoRead(fd, dst, to_write);
    if (nread <= 0) return 0;
    if (sceMp3NotifyAddStreamData(handle, nread) < 0) return 0;
    return 1;
}

static int mp3_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;

    SceUID fd = -1;
    for (int i = 0; i < g_bgm_candidate_count; ++i) {
        fd = sceIoOpen(g_bgm_candidates[i], PSP_O_RDONLY, 0777);
        if (fd >= 0) break;
    }
    if (fd < 0) {
        snprintf(g_bgm_status, sizeof(g_bgm_status), "ERR-OPEN");
        return 0;
    }

    int rc = sceMp3InitResource();
    if (rc < 0) {
        snprintf(g_bgm_status, sizeof(g_bgm_status), "ERR-RES:%08X", (unsigned int)rc);
        sceIoClose(fd);
        return 0;
    }

    SceOff file_end = sceIoLseek32(fd, 0, PSP_SEEK_END);
    SceMp3InitArg mp3_arg;
    memset(&mp3_arg, 0, sizeof(mp3_arg));
    mp3_arg.mp3StreamStart = find_mp3_frame_start(fd, file_end);
    mp3_arg.mp3StreamEnd   = file_end;
    mp3_arg.mp3Buf         = g_mp3_buf;
    mp3_arg.mp3BufSize     = (SceInt32)sizeof(g_mp3_buf);
    mp3_arg.pcmBuf         = g_mp3_pcm_buf;
    mp3_arg.pcmBufSize     = (SceInt32)sizeof(g_mp3_pcm_buf);

    SceInt32 handle = sceMp3ReserveMp3Handle(&mp3_arg);
    if (handle < 0) {
        snprintf(g_bgm_status, sizeof(g_bgm_status), "ERR-RSV:%08X", (unsigned int)handle);
        sceMp3TermResource();
        sceIoClose(fd);
        return 0;
    }

    mp3_fill_stream(fd, handle);
    rc = sceMp3Init(handle);
    if (rc < 0) {
        snprintf(g_bgm_status, sizeof(g_bgm_status), "ERR-INIT:%08X", (unsigned int)rc);
        sceMp3ReleaseMp3Handle(handle);
        sceMp3TermResource();
        sceIoClose(fd);
        return 0;
    }

    sceMp3SetLoopNum(handle, -1);

    int rate = sceMp3GetSamplingRate(handle);
    int ch = sceMp3GetMp3ChannelNum(handle);
    int reserved = sceMp3GetMaxOutputSample(handle);
    if (reserved < 17 || reserved > 4111) {
        reserved = 1152;
    }
    rc = sceAudioSRCChReserve(reserved, rate, ch);
    if (rc < 0) {
        snprintf(g_bgm_status, sizeof(g_bgm_status), "ERR-SRC:%08X", (unsigned int)rc);
        sceMp3ReleaseMp3Handle(handle);
        sceMp3TermResource();
        sceIoClose(fd);
        return 0;
    }

    g_bgm_active = 1;
    snprintf(g_bgm_status, sizeof(g_bgm_status), "PLAY");

    while (!g_mp3_stop) {
        if (g_bgm_paused) {
            snprintf(g_bgm_status, sizeof(g_bgm_status), "PAUSE");
            sceKernelDelayThread(10000);
            continue;
        }
        snprintf(g_bgm_status, sizeof(g_bgm_status), "PLAY");

        if (sceMp3CheckStreamDataNeeded(handle) > 0) {
            mp3_fill_stream(fd, handle);
        }

        SceShort16 *pcm = NULL;
        SceInt32 decoded = sceMp3Decode(handle, &pcm);
        if (decoded > 0 && pcm != NULL && ch > 0) {
            int samples = decoded / (2 * ch);
            if (samples != reserved && samples >= 17 && samples <= 4111) {
                while (sceAudioSRCChRelease() == (int)SCE_AUDIO_ERROR_OUTPUT_BUSY) {
                    sceKernelDelayThread(1000);
                }
                reserved = samples;
                sceAudioSRCChReserve(reserved, rate, ch);
            }
            sceAudioSRCOutputBlocking(calc_bgm_hw_vol(), pcm);
        } else if (decoded == 0 || decoded == (SceInt32)0x80671402) {
            sceMp3ResetPlayPosition(handle);
        } else {
            sceKernelDelayThread(5000);
        }
    }

    g_bgm_active = 0;
    while (sceAudioSRCChRelease() == (int)SCE_AUDIO_ERROR_OUTPUT_BUSY) {
        sceKernelDelayThread(1000);
    }
    sceMp3ReleaseMp3Handle(handle);
    sceMp3TermResource();
    sceIoClose(fd);
    return 0;
}

static void stop_mp3(void) {
    if (g_mp3_thid >= 0) {
        g_mp3_stop = 1;
        sceKernelWaitThreadEnd(g_mp3_thid, NULL);
        sceKernelDeleteThread(g_mp3_thid);
        g_mp3_thid = -1;
    }
    g_bgm_active = 0;
}

void audio_init(const char *exe_path, const char *bgm_filename) {
    memset(g_voices, 0, sizeof(g_voices));
    memset(g_sfx_mix_buf, 0, sizeof(g_sfx_mix_buf));
    build_test_sfx();

    g_sfx_stop = 0;
    g_mp3_stop = 0;
    g_pcmq_head = 0;
    g_pcmq_tail = 0;
    g_bgm_active = 0;
    g_bgm_paused = 0;
    g_step_want_active = 0;
    g_step_want_surf = SURF_GRASS;
    g_step_cur_surf = -1;
    g_step_pos = 0;
    g_cur_bgm_name[0] = '\0';
    snprintf(g_bgm_status, sizeof(g_bgm_status), "NONE");

    g_sfx_ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL,
                                 PSP_AUDIO_SAMPLE_ALIGN(SFX_MIX_SAMPLES),
                                 PSP_AUDIO_FORMAT_STEREO);
    if (g_sfx_ch >= 0) {
        g_sfx_thid = sceKernelCreateThread("SfxThread", sfx_thread, 0x12, 0x4000, PSP_THREAD_ATTR_USER, NULL);
        if (g_sfx_thid >= 0) {
            sceKernelStartThread(g_sfx_thid, 0, NULL);
        }
    }

    if (sceUtilityLoadModule(PSP_MODULE_AV_AVCODEC) == 0) g_avcodec_loaded = 1;
    if (sceUtilityLoadModule(PSP_MODULE_AV_MP3) == 0)     g_mp3mod_loaded = 1;

    if (bgm_filename != NULL && bgm_filename[0] != '\0') {
        audio_play_bgm(exe_path, bgm_filename);
    }
}

void audio_play_bgm(const char *exe_path, const char *bgm_filename) {
    if (bgm_filename == NULL || bgm_filename[0] == '\0') {
        return;
    }
    if (strcmp(g_cur_bgm_name, bgm_filename) == 0 && g_bgm_active) {
        return;
    }

    char dir_prefix[200];
    dir_prefix[0] = '\0';
    if (exe_path != NULL && exe_path[0] != '\0') {
        const char *slash = strrchr(exe_path, '/');
        const char *bslash = strrchr(exe_path, '\\');
        if (bslash != NULL && (slash == NULL || bslash > slash)) slash = bslash;
        if (slash != NULL) {
            size_t dlen = (size_t)(slash - exe_path + 1);
            if (dlen < sizeof(dir_prefix)) {
                memcpy(dir_prefix, exe_path, dlen);
                dir_prefix[dlen] = '\0';
            }
        }
    }

    char cand[4][256];
    int nc = 0;
    snprintf(cand[nc++], sizeof(cand[0]), "%smusic/%s", dir_prefix, bgm_filename);
    snprintf(cand[nc++], sizeof(cand[0]), "%s%s", dir_prefix, bgm_filename);
    snprintf(cand[nc++], sizeof(cand[0]), "music/%s", bgm_filename);
    snprintf(cand[nc++], sizeof(cand[0]), "%s", bgm_filename);

    int found = 0;
    for (int i = 0; i < nc; ++i) {
        SceUID test_fd = sceIoOpen(cand[i], PSP_O_RDONLY, 0777);
        if (test_fd >= 0) {
            sceIoClose(test_fd);
            found = 1;
            break;
        }
    }
    if (!found && strcmp(bgm_filename, "bgm.mp3") != 0) {
        if (g_bgm_active && strcmp(g_cur_bgm_name, "bgm.mp3") == 0) {
            return;
        }
        bgm_filename = "bgm.mp3";
        nc = 0;
        snprintf(cand[nc++], sizeof(cand[0]), "%sbgm.mp3", dir_prefix);
        snprintf(cand[nc++], sizeof(cand[0]), "bgm.mp3");
        snprintf(cand[nc++], sizeof(cand[0]), "ms0:/bgm.mp3");
    }

    stop_mp3();
    g_bgm_candidate_count = nc;
    for (int i = 0; i < nc; ++i) {
        memcpy(g_bgm_candidates[i], cand[i], sizeof(g_bgm_candidates[0]));
        g_bgm_candidates[i][sizeof(g_bgm_candidates[0]) - 1] = '\0';
    }
    snprintf(g_cur_bgm_name, sizeof(g_cur_bgm_name), "%s", bgm_filename);

    g_mp3_stop = 0;
    g_bgm_paused = 0;
    g_mp3_thid = sceKernelCreateThread("Mp3Thread", mp3_thread, 0x13, 0x8000, PSP_THREAD_ATTR_USER, NULL);
    if (g_mp3_thid >= 0) {
        sceKernelStartThread(g_mp3_thid, 0, NULL);
    }
}

void audio_term(void) {
    g_step_want_active = 0;
    stop_mp3();
    g_sfx_stop = 1;

    if (g_sfx_thid >= 0) {
        sceKernelWaitThreadEnd(g_sfx_thid, NULL);
        sceKernelDeleteThread(g_sfx_thid);
        g_sfx_thid = -1;
    }
    if (g_sfx_ch >= 0) {
        sceAudioChRelease(g_sfx_ch);
        g_sfx_ch = -1;
    }
    if (g_mp3mod_loaded) {
        sceUtilityUnloadModule(PSP_MODULE_AV_MP3);
        g_mp3mod_loaded = 0;
    }
    if (g_avcodec_loaded) {
        sceUtilityUnloadModule(PSP_MODULE_AV_AVCODEC);
        g_avcodec_loaded = 0;
    }
}

void audio_set_sfx_pcm(SfxId id, const s16 *pcm, int samples) {
    if ((unsigned int)id < (unsigned int)SFX_COUNT && pcm != NULL && samples > 0) {
        for (int v = 0; v < SFX_VOICES_MAX; ++v) {
            if (g_voices[v].active && g_voices[v].pcm == g_clips[id].pcm) {
                g_voices[v].active = 0;
            }
        }
        g_clips[id].pcm = pcm;
        g_clips[id].length_samples = samples;
    }
}

void audio_set_step_pcm(int surf_id, const s16 *pcm, int samples) {
    if (surf_id >= 0 && surf_id < SURF_COUNT && pcm != NULL && samples > 0) {
        g_step_clips[surf_id].pcm = pcm;
        g_step_clips[surf_id].length_samples = samples;
    }
}

void audio_clear_external_pcms(void) {
    g_step_want_active = 0;
    g_pending_sfx_mask = 0;
    g_pcmq_tail = g_pcmq_head;
    for (int v = 0; v < SFX_VOICES_MAX; ++v) {
        g_voices[v].active = 0;
    }
    build_test_sfx();
    if (g_sfx_thid >= 0) {
        /* Wait one 512-sample audio block (~11.6 ms) so SfxThread exits any in-flight reads before free() */
        sceKernelDelayThread(15000);
    }
}

void audio_play_sfx(SfxId id) {
    if ((unsigned int)id < (unsigned int)SFX_COUNT) {
        g_pending_sfx_mask |= (1u << (unsigned int)id);
    }
}

void audio_play_pcm(const s16 *pcm, int samples) {
    if (pcm == NULL || samples <= 0) {
        return;
    }
    u32 head = g_pcmq_head;
    u32 next = (head + 1u) & PCMQ_MASK;
    if (next != g_pcmq_tail) {
        g_pcmq_pcm[head] = pcm;
        g_pcmq_len[head] = samples;
        __asm__ volatile("" ::: "memory");
        g_pcmq_head = next;
    }
}

void audio_set_footstep(int active, int surf_id) {
    if (surf_id >= 0 && surf_id < SURF_COUNT) {
        g_step_want_surf = surf_id;
    }
    g_step_want_active = active ? 1 : 0;
}

void audio_toggle_bgm_pause(void) {
    if (g_bgm_active) {
        g_bgm_paused = !g_bgm_paused;
    }
}

int audio_is_bgm_active(void) {
    return g_bgm_active;
}

int audio_is_bgm_paused(void) {
    return g_bgm_paused;
}

const char *audio_get_bgm_status(void) {
    return g_bgm_status;
}

void audio_set_volumes(int master_0_10, int music_0_10, int sfx_0_10) {
    if (master_0_10 < 0) master_0_10 = 0;
    if (master_0_10 > 10) master_0_10 = 10;
    if (music_0_10 < 0) music_0_10 = 0;
    if (music_0_10 > 10) music_0_10 = 10;
    if (sfx_0_10 < 0) sfx_0_10 = 0;
    if (sfx_0_10 > 10) sfx_0_10 = 10;
    g_vol_master = master_0_10;
    g_vol_music = music_0_10;
    g_vol_sfx = sfx_0_10;
}

void audio_set_bgm_muffle(int level) {
    g_bgm_muffle = (level < 0) ? 0 : level;
}