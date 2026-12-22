#include "game/party.h"
#include "core/audio.h"
#include "ui/dialogue.h"
#include "ui/font.h"
#include "world/world_load.h"

#include <math.h>
#include <psprtc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int g_stat_table[5][7][11] = {
    /* NINTEN */
    {
        {60, 88, 121, 160, 205, 254, 308, 365, 425, 487, 550},
        {25, 38,  54,  73,  94, 118, 144, 171, 200, 230, 260},
        {10, 21,  34,  49,  66,  85, 106, 128, 152, 176, 200},
        { 7, 11,  16,  21,  28,  36,  44,  52,  61,  71,  80},
        { 6, 10,  15,  21,  28,  35,  43,  52,  61,  70,  80},
        { 5, 11,  18,  26,  36,  47,  58,  70,  83,  97, 110},
        { 8, 10,  13,  17,  20,  25,  29,  34,  39,  44,  50}
    },
    /* ANA */
    {
        {40, 65, 95, 130, 170, 214, 263, 314, 368, 424, 480},
        {30, 47, 69,  93, 122, 153, 187, 223, 261, 300, 340},
        { 6, 12, 19,  27,  37,  47,  59,  71,  84,  97, 140},
        { 3,  6, 11,  16,  21,  28,  34,  42,  49,  57,  65},
        { 8, 12, 18,  24,  31,  40,  48,  58,  67,  78,  88},
        { 8, 14, 22,  31,  41,  52,  65,  78,  91, 106, 120},
        { 6,  8, 10,  13,  16,  19,  23,  27,  31,  35,  40}
    },
    /* LLOYD */
    {
        {80, 109, 145, 186, 234, 286, 343, 404, 467, 533, 600},
        { 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0},
        { 2,   6,  10,  16,  22,  29,  36,  44,  53,  61,  70},
        {10,  14,  20,  26,  34,  42,  50,  60,  69,  80,  90},
        {10,  15,  21,  27,  35,  44,  53,  63,  73,  84,  95},
        {10,  18,  29,  41,  54,  69,  86, 103, 122, 141, 160},
        { 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0}
    },
    /* TEDDY */
    {
        {80, 111, 150, 195, 245, 302, 363, 429, 497, 568, 640},
        { 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0},
        { 8,  20,  34,  51,  71,  92, 115, 140, 166, 193, 220},
        {10,  16,  22,  30,  40,  50,  61,  72,  85,  97, 110},
        {10,  15,  21,  29,  38,  48,  58,  69,  81,  93, 105},
        { 3,   8,  14,  21,  29,  37,  47,  57,  68,  79,  90},
        { 8,  11,  14,  19,  23,  29,  34,  40,  47,  53,  60}
    },
    /* PIPPI */
    {
        {80, 111, 150, 195, 245, 302, 363, 429, 497, 568, 640},
        { 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0},
        { 8,  20,  34,  51,  71,  92, 115, 140, 166, 193, 220},
        {10,  16,  22,  30,  40,  50,  61,  72,  85,  97, 110},
        {10,  15,  21,  29,  38,  48,  58,  69,  81,  93, 105},
        { 3,   8,  14,  21,  29,  37,  47,  57,  68,  79,  90},
        { 8,  11,  14,  19,  23,  29,  34,  40,  47,  53,  60}
    }
};

static PartyMemberState g_members[MAX_PARTY_MEMBERS];
static int g_party_order[MAX_PARTY_MEMBERS];
static int g_party_count = 0;
static InvSlot g_key_items[MAX_KEY_SLOTS];
static int g_key_count = 0;
static u32 g_cash = 0;
static u32 g_bank = 0;
static GameSettings g_settings = {0, 0, 0, 10, 10, 10};
static u32 g_psi_rng = 0x19890727u;

static float psi_randf(void)
{
    u64 tk = 0;
    sceRtcGetCurrentTick(&tk);
    g_psi_rng ^= (u32)tk;
    g_psi_rng ^= g_psi_rng << 13;
    g_psi_rng ^= g_psi_rng >> 17;
    g_psi_rng ^= g_psi_rng << 5;
    if (g_psi_rng == 0u) g_psi_rng = 0x19890727u;
    return (float)(g_psi_rng & 0xFFFFu) / 65535.0f;
}

static int level_to_exp(int lvl)
{
    if (lvl <= 1) return 0;
    if (lvl > 30) lvl = 30;
    return (lvl * lvl * (lvl + 1) * 3) / 4;
}

static int calc_stat_for_level(int char_id, StatId stat, int level)
{
    if (char_id < 0 || char_id >= 5 || stat < 0 || stat >= 7) return 0;
    int tens = level / 10;
    if (tens > 9) tens = 9;
    int units = level - tens * 10;
    int lo = g_stat_table[char_id][stat][tens];
    int hi = g_stat_table[char_id][stat][tens + 1];
    return lo + ((hi - lo) * units) / 10;
}

static int find_battle_skill_id(const char *skill_id)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded || !skill_id || !skill_id[0]) return -1;
    for (u16 i = 0; i < ui->hdr.battle_skill_count; ++i)
    {
        if (strcmp(&ui->str_pool[ui->battle_skills[i].id_off], skill_id) == 0)
            return (int)i;
    }
    return -1;
}

int party_find_item_id(const char *item_id)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded || !item_id || !item_id[0]) return -1;
    for (u16 i = 0; i < ui->hdr.item_count; ++i)
    {
        if (strcmp(&ui->str_pool[ui->items[i].id_off], item_id) == 0)
            return (int)i;
    }
    return -1;
}

const UiItemDef *party_get_item_def(int item_id)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded || item_id < 0 || item_id >= (int)ui->hdr.item_count) return NULL;
    return &ui->items[item_id];
}

static void init_member_defaults(PartyMemberState *m, int char_id, const char *name)
{
    memset(m, 0, sizeof(*m));
    m->char_id = (u8)char_id;
    snprintf(m->nickname, sizeof(m->nickname), "%s", name);
    m->level = 1;
    m->exp = 0;
    for (int i = 0; i < MAX_INV_SLOTS; ++i)
        m->items[i].item_id = -1;
    for (int s = 0; s < 7; ++s)
        m->base_stats[s] = calc_stat_for_level(char_id, (StatId)s, 1);
    m->hp = m->base_stats[STAT_MAXHP];
    m->pp = m->base_stats[STAT_MAXPP];
}

void party_init(void)
{
    memset(g_members, 0, sizeof(g_members));
    memset(g_key_items, 0, sizeof(g_key_items));
    for (int i = 0; i < MAX_KEY_SLOTS; ++i)
        g_key_items[i].item_id = -1;

    g_party_count = 0;
    g_key_count = 0;
    g_cash = 0;
    g_bank = 0;

    g_settings.text_speed = 0;
    g_settings.menu_flavor = 0;
    g_settings.button_prompts = 0;
    g_settings.master_vol = 10;
    g_settings.music_vol = 10;
    g_settings.sfx_vol = 10;

    init_member_defaults(&g_members[CHAR_NINTEN], CHAR_NINTEN, "Ninten");
    g_members[CHAR_NINTEN].active = 1;
    {
        int cap = party_find_item_id("BaseballCap");
        if (cap >= 0)
        {
            const UiItemDef *d = party_get_item_def(cap);
            g_members[CHAR_NINTEN].items[0].item_id = (s16)cap;
            g_members[CHAR_NINTEN].items[0].equipped = 1;
            g_members[CHAR_NINTEN].items[0].doses = d ? d->doses : 1;
            g_members[CHAR_NINTEN].item_count = 1;
        }
        int card = party_find_item_id("CashCard");
        if (card >= 0)
        {
            const UiItemDef *d = party_get_item_def(card);
            g_key_items[0].item_id = (s16)card;
            g_key_items[0].equipped = 0;
            g_key_items[0].doses = d ? d->doses : 1;
            g_key_count = 1;
        }
        const char *init_skills[2] = {"strike", "splitShot"};
        for (int i = 0; i < 2; ++i)
        {
            int sid = find_battle_skill_id(init_skills[i]);
            if (sid >= 0 && g_members[CHAR_NINTEN].learned_count < MAX_MEMBER_SKILLS)
                g_members[CHAR_NINTEN].learned_skills[g_members[CHAR_NINTEN].learned_count++] = (s16)sid;
        }
    }

    g_party_order[g_party_count++] = CHAR_NINTEN;

    ui_set_flavor(g_settings.menu_flavor);
    audio_set_volumes(g_settings.master_vol, g_settings.music_vol, g_settings.sfx_vol);
    audio_set_bgm_muffle(0);
}

int party_get_count(void) { return g_party_count; }

const PartyMemberState *party_get_member(int slot_idx)
{
    if (slot_idx < 0 || slot_idx >= g_party_count) return NULL;
    return &g_members[g_party_order[slot_idx]];
}

PartyMemberState *party_get_member_mut(int slot_idx)
{
    if (slot_idx < 0 || slot_idx >= g_party_count) return NULL;
    return &g_members[g_party_order[slot_idx]];
}

int party_get_key_count(void) { return g_key_count; }

const InvSlot *party_get_key_slot(int idx)
{
    if (idx < 0 || idx >= g_key_count) return NULL;
    return &g_key_items[idx];
}

int party_get_stat(const PartyMemberState *m, StatId stat)
{
    if (!m || stat < 0 || stat >= 7) return 0;
    int val = m->base_stats[stat] + m->perm_boosts[stat];
    for (int i = 0; i < m->item_count && i < MAX_INV_SLOTS; ++i)
    {
        if (m->items[i].equipped)
        {
            const UiItemDef *d = party_get_item_def(m->items[i].item_id);
            if (d) val += (int)d->boost[stat];
        }
    }
    return (val < 0) ? 0 : val;
}

int party_exp_for_next_level(const PartyMemberState *m)
{
    return m ? level_to_exp(m->level + 1) : 0;
}

int party_can_add_item(int item_id)
{
    const UiItemDef *d = party_get_item_def(item_id);
    if (!d) return 0;
    if (d->keyitem) return g_key_count < MAX_KEY_SLOTS;
    for (int i = 0; i < g_party_count; ++i)
    {
        const PartyMemberState *m = party_get_member(i);
        if (m && m->item_count < MAX_INV_SLOTS) return 1;
    }
    return 0;
}

int party_add_item(int item_id)
{
    const UiItemDef *d = party_get_item_def(item_id);
    if (!d) return -1;
    if (d->keyitem)
    {
        if (g_key_count >= MAX_KEY_SLOTS) return -1;
        g_key_items[g_key_count].item_id = (s16)item_id;
        g_key_items[g_key_count].equipped = 0;
        g_key_items[g_key_count].doses = d->doses;
        ++g_key_count;
        return 0;
    }
    for (int i = 0; i < g_party_count; ++i)
    {
        PartyMemberState *m = party_get_member_mut(i);
        if (m && m->item_count < MAX_INV_SLOTS)
        {
            InvSlot *s = &m->items[m->item_count++];
            s->item_id = (s16)item_id;
            s->equipped = 0;
            s->doses = d->doses;
            return i;
        }
    }
    return -1;
}

int party_can_use_item(const PartyMemberState *m, int item_id)
{
    const UiItemDef *d = party_get_item_def(item_id);
    if (!m || !d || m->char_id >= 5) return 0;
    return (d->can_use_mask & (1u << m->char_id)) != 0;
}

int party_can_equip_item(const PartyMemberState *m, int item_id)
{
    const UiItemDef *d = party_get_item_def(item_id);
    if (!m || !d || d->keyitem || d->slot >= 4) return 0;
    if (d->act_fn[0] != 1 && d->act_fn[1] != 1) return 0;
    return party_can_use_item(m, item_id);
}

int party_can_consume_item(const PartyMemberState *m, int item_id)
{
    const UiItemDef *d = party_get_item_def(item_id);
    if (!m || !d || m->char_id >= 5) return 0;
    return (d->can_consume_mask & (1u << m->char_id)) != 0;
}

int party_get_equipped_inv_idx(const PartyMemberState *m, int equip_slot)
{
    if (!m || equip_slot < 0 || equip_slot >= 4) return -1;
    for (int i = 0; i < m->item_count && i < MAX_INV_SLOTS; ++i)
    {
        if (m->items[i].equipped)
        {
            const UiItemDef *d = party_get_item_def(m->items[i].item_id);
            if (d && (int)d->slot == equip_slot) return i;
        }
    }
    return -1;
}

int party_get_equipped_item_id(const PartyMemberState *m, int equip_slot)
{
    int idx = party_get_equipped_inv_idx(m, equip_slot);
    return (idx >= 0) ? (int)m->items[idx].item_id : -1;
}

const char *party_get_equipped_name(const PartyMemberState *m, int equip_slot)
{
    const UiAssets *ui = world_get_ui();
    int iid = party_get_equipped_item_id(m, equip_slot);
    if (iid >= 0 && ui->loaded)
        return &ui->str_pool[ui->items[iid].name_off];
    return "None";
}

static int calc_boost_total(const UiItemDef *d)
{
    static const int coeff[7] = {2, 2, 3, 2, 1, 1, 1};
    if (!d) return 0;
    int t = 0;
    for (int i = 0; i < 7; ++i)
        t += (int)d->boost[i] * coeff[i];
    return t;
}

int party_is_item_better(const PartyMemberState *m, int item_id)
{
    const UiItemDef *nd = party_get_item_def(item_id);
    if (!m || !nd || nd->slot >= 4) return 0;
    int eq_id = party_get_equipped_item_id(m, nd->slot);
    int cur_tot = (eq_id >= 0) ? calc_boost_total(party_get_item_def(eq_id)) : 0;
    int new_tot = calc_boost_total(nd);
    if (new_tot > cur_tot) return 1;
    if (new_tot < cur_tot) return -1;
    return 0;
}

int party_equip_inv_slot(PartyMemberState *m, int inv_idx)
{
    if (!m || inv_idx < 0 || inv_idx >= m->item_count) return 0;
    int iid = m->items[inv_idx].item_id;
    const UiItemDef *d = party_get_item_def(iid);
    if (!d || d->slot >= 4) return 0;
    int old_idx = party_get_equipped_inv_idx(m, d->slot);
    if (old_idx >= 0)
        m->items[old_idx].equipped = 0;
    m->items[inv_idx].equipped = 1;
    return 1;
}

int party_unequip_inv_slot(PartyMemberState *m, int inv_idx)
{
    if (!m || inv_idx < 0 || inv_idx >= m->item_count || !m->items[inv_idx].equipped) return 0;
    m->items[inv_idx].equipped = 0;
    return 1;
}

void party_unequip_equip_slot(PartyMemberState *m, int equip_slot)
{
    int idx = party_get_equipped_inv_idx(m, equip_slot);
    if (idx >= 0) m->items[idx].equipped = 0;
}

void party_drop_inv_slot(PartyMemberState *m, int inv_idx)
{
    if (!m || inv_idx < 0 || inv_idx >= m->item_count) return;
    for (int i = inv_idx; i + 1 < m->item_count; ++i)
        m->items[i] = m->items[i + 1];
    --m->item_count;
    m->items[m->item_count].item_id = -1;
    m->items[m->item_count].equipped = 0;
    m->items[m->item_count].doses = 0;
}

int party_give_item(PartyMemberState *src, int inv_idx, PartyMemberState *dst)
{
    if (!src || !dst || src == dst || inv_idx < 0 || inv_idx >= src->item_count) return 0;
    if (dst->item_count >= MAX_INV_SLOTS) return 0;
    InvSlot moved = src->items[inv_idx];
    moved.equipped = 0;
    party_drop_inv_slot(src, inv_idx);
    dst->items[dst->item_count++] = moved;
    return 1;
}

void party_swap_items(PartyMemberState *src, int src_idx, PartyMemberState *dst, int dst_idx)
{
    if (!src || !dst || src_idx < 0 || src_idx >= src->item_count || dst_idx < 0 || dst_idx >= dst->item_count)
        return;
    InvSlot a = src->items[src_idx];
    InvSlot b = dst->items[dst_idx];
    a.equipped = 0;
    b.equipped = 0;
    src->items[src_idx] = b;
    dst->items[dst_idx] = a;
}

void party_switch_slots(PartyMemberState *m, int idx_a, int idx_b)
{
    if (!m || idx_a < 0 || idx_b < 0 || idx_a >= m->item_count || idx_b >= m->item_count) return;
    InvSlot tmp = m->items[idx_a];
    m->items[idx_a] = m->items[idx_b];
    m->items[idx_b] = tmp;
}

static int calc_sort_score(const InvSlot *sl)
{
    const int STEP = 100000;
    const int STEP_SLOT = 10000;
    const UiItemDef *d = party_get_item_def(sl->item_id);
    if (!d) return 0;
    int boost_tot = 0;
    for (int i = 0; i < 7; ++i) boost_tot += (int)d->boost[i] * ((i <= 1) ? 2 : ((i == 2) ? 3 : ((i == 3) ? 2 : 1)));
    int is_eq_item = (d->act_fn[0] == 1 || d->act_fn[1] == 1) && d->slot < 4;

    if (d->keyitem)         return 1 * STEP;
    if (d->is_battle_usable)return 6 * STEP;
    if (d->status_heal_mask)return 8 * STEP;
    if (is_eq_item)
    {
        int base = sl->equipped ? (1 * STEP) : (2 * STEP);
        return base + (4 - (int)d->slot) * STEP_SLOT + boost_tot;
    }
    if (boost_tot > 0)      return 3 * STEP + boost_tot;
    if (d->pp_recover > 0)  return 9 * STEP + (int)d->pp_recover;
    if (d->hp_recover > 0)  return 10 * STEP + (int)d->hp_recover;
    if (d->act_fn[0] == 2)  return 7 * STEP;
    if (d->act_fn[0] == 3)  return 5 * STEP;
    return 4 * STEP;
}

static int cmp_inv_sort(const void *a, const void *b)
{
    const UiAssets *ui = world_get_ui();
    const InvSlot *ia = (const InvSlot *)a;
    const InvSlot *ib = (const InvSlot *)b;
    int sa = calc_sort_score(ia);
    int sb = calc_sort_score(ib);
    if (sa != sb) return (sb > sa) ? 1 : -1;
    const UiItemDef *da = party_get_item_def(ia->item_id);
    const UiItemDef *db = party_get_item_def(ib->item_id);
    if (ui->loaded && da && db)
        return strcmp(&ui->str_pool[da->sort_name_off], &ui->str_pool[db->sort_name_off]);
    return 0;
}

void party_sort_auto(PartyMemberState *m)
{
    if (!m || m->item_count <= 1) return;
    qsort(m->items, (size_t)m->item_count, sizeof(InvSlot), cmp_inv_sort);
}

int party_transform_inv_slot(PartyMemberState *m, int inv_idx, char *out_msg, int out_sz)
{
    if (!m || inv_idx < 0 || inv_idx >= m->item_count) return 0;
    const UiItemDef *d = party_get_item_def(m->items[inv_idx].item_id);
    if (!d || d->transform_id < 0) return 0;
    const UiItemDef *nd = party_get_item_def(d->transform_id);
    if (!nd) return 0;

    if (out_msg && out_sz > 0)
    {
        const UiAssets *ui = world_get_ui();
        const char *old_n = &ui->str_pool[d->name_off];
        const char *new_n = &ui->str_pool[nd->name_off];
        if (strcmp(old_n, "Apple") == 0)
            snprintf(out_msg, (size_t)out_sz, "The Apple turned into Apple Slices!");
        else if (strcmp(old_n, "Banana") == 0)
            snprintf(out_msg, (size_t)out_sz, "The Banana turned into a Banana Gun!");
        else if (strcmp(old_n, "Bread") == 0)
            snprintf(out_msg, (size_t)out_sz, "The Bread turned into Crumbs!");
        else
            snprintf(out_msg, (size_t)out_sz, "The %s turned into %s!", old_n, new_n);
    }
    m->items[inv_idx].item_id = d->transform_id;
    m->items[inv_idx].equipped = 0;
    m->items[inv_idx].doses = nd->doses;
    return 1;
}

static void clamp_hp_pp(PartyMemberState *m)
{
    int mhp = party_get_stat(m, STAT_MAXHP);
    int mpp = party_get_stat(m, STAT_MAXPP);
    if (m->hp > mhp) m->hp = mhp;
    if (m->hp < 0) m->hp = 0;
    if (m->pp > mpp) m->pp = mpp;
    if (m->pp < 0) m->pp = 0;
}

int party_consume_inv_slot(PartyMemberState *src, int inv_idx, PartyMemberState *dst,
                           char *out_msgs[8], int msg_stride, int *out_msg_count)
{
    const UiAssets *ui = world_get_ui();
    *out_msg_count = 0;
    if (!src || !dst || !ui->loaded || inv_idx < 0 || inv_idx >= src->item_count) return 0;

    int iid = src->items[inv_idx].item_id;
    const UiItemDef *d = party_get_item_def(iid);
    if (!d) return 0;

    const char *fail_str = (d->act_fail_off[0] != 0) ? &ui->str_pool[d->act_fail_off[0]] : "";
    if (!party_can_consume_item(dst, iid))
    {
        snprintf(out_msgs[0], (size_t)msg_stride, "%s won't use %s%s.", dst->nickname,
                 &ui->str_pool[d->art3_off], &ui->str_pool[d->name_off]);
        if (strstr(fail_str, "swallow") != NULL)
            snprintf(out_msgs[0], (size_t)msg_stride, "%s won't swallow %s%s.", dst->nickname,
                     &ui->str_pool[d->art3_off], &ui->str_pool[d->name_off]);
        else if (strstr(fail_str, "eat") != NULL)
            snprintf(out_msgs[0], (size_t)msg_stride, "%s won't eat %s%s.", dst->nickname,
                     &ui->str_pool[d->art3_off], &ui->str_pool[d->name_off]);
        *out_msg_count = 1;
        return 0;
    }

    if ((dst->ailment_mask & (1u << 7)) && d->is_food) /* nausea */
    {
        snprintf(out_msgs[0], (size_t)msg_stride, "%s has no appetite at all...", dst->nickname);
        *out_msg_count = 1;
        return 0;
    }

    int any_ok = 0;
    if (d->hp_recover > 0)
    {
        any_ok = 1;
        dst->hp += (int)d->hp_recover;
        int mhp = party_get_stat(dst, STAT_MAXHP);
        if (dst->hp >= mhp)
        {
            dst->hp = mhp;
            snprintf(out_msgs[(*out_msg_count)++], (size_t)msg_stride, "%s's HP was maxed out!", dst->nickname);
        }
        else
        {
            snprintf(out_msgs[(*out_msg_count)++], (size_t)msg_stride, "%s recovered %d HP!", dst->nickname, (int)d->hp_recover);
        }
    }

    if (d->pp_recover > 0 && party_get_stat(dst, STAT_MAXPP) > 0)
    {
        any_ok = 1;
        dst->pp += (int)d->pp_recover;
        int mpp = party_get_stat(dst, STAT_MAXPP);
        if (dst->pp >= mpp)
        {
            dst->pp = mpp;
            snprintf(out_msgs[(*out_msg_count)++], (size_t)msg_stride, "%s's PP was maxed out!", dst->nickname);
        }
        else
        {
            snprintf(out_msgs[(*out_msg_count)++], (size_t)msg_stride, "%s recovered %d PP!", dst->nickname, (int)d->pp_recover);
        }
    }

    if (d->status_heal_mask != 0)
    {
        int healed_cnt = 0;
        int healed_last = -1;
        int fail_last = -1;
        for (int b = 0; b < STATUS_AIL_COUNT; ++b)
        {
            if (d->status_heal_mask & (1u << b))
            {
                if (dst->ailment_mask & (1u << b))
                {
                    dst->ailment_mask &= (u16)~(1u << b);
                    if (b == 13 && dst->hp == 0) dst->hp = party_get_stat(dst, STAT_MAXHP);
                    ++healed_cnt;
                    healed_last = b;
                    any_ok = 1;
                }
                else
                {
                    fail_last = b;
                }
            }
        }
        if (healed_cnt > 1 && *out_msg_count < 8)
            snprintf(out_msgs[(*out_msg_count)++], (size_t)msg_stride, "%s was healed of all statuses!", dst->nickname);
        else if (healed_cnt == 1 && healed_last >= 0 && healed_last < (int)ui->hdr.status_count && *out_msg_count < 8)
            snprintf(out_msgs[(*out_msg_count)++], (size_t)msg_stride, "%s (%s)", dst->nickname, &ui->str_pool[ui->statuses[healed_last].heal_ok_off]);
        else if (healed_cnt == 0 && fail_last >= 0 && fail_last < (int)ui->hdr.status_count && *out_msg_count < 8)
            snprintf(out_msgs[(*out_msg_count)++], (size_t)msg_stride, "%s", &ui->str_pool[ui->statuses[fail_last].heal_fail_off]);
    }

    static const char *boost_names[7] = {"Max HP", "Max PP", "Offense", "Defense", "Speed", "IQ", "Guts"};
    for (int s = 0; s < 7; ++s)
    {
        if (d->boost[s] > 0 && *out_msg_count < 8)
        {
            any_ok = 1;
            dst->perm_boosts[s] += (int)d->boost[s];
            if (s == STAT_MAXHP) dst->hp += (int)d->boost[s];
            if (s == STAT_MAXPP) dst->pp += (int)d->boost[s];
            snprintf(out_msgs[(*out_msg_count)++], (size_t)msg_stride, "%s's %s increased by %d!",
                     dst->nickname, boost_names[s], (int)d->boost[s]);
        }
    }

    clamp_hp_pp(dst);

    if (any_ok && !d->reusable)
    {
        if (src->items[inv_idx].doses > 1)
            --src->items[inv_idx].doses;
        else
            party_drop_inv_slot(src, inv_idx);
    }
    return any_ok;
}

static int member_has_battle_skill(const PartyMemberState *m, int battle_skill_idx)
{
    if (!m || battle_skill_idx < 0) return 0;
    for (int i = 0; i < m->learned_count; ++i)
        if (m->learned_skills[i] == (s16)battle_skill_idx) return 1;
    return 0;
}

int party_has_field_skill(const PartyMemberState *m, int field_skill_idx)
{
    const UiAssets *ui = world_get_ui();
    if (!m || !ui->loaded || field_skill_idx < 0 || field_skill_idx >= (int)ui->hdr.field_skill_count) return 0;
    const UiFieldSkill *fs = &ui->field_skills[field_skill_idx];
    if (m->char_id < 5 && ((fs->usable_mask & (1u << m->char_id)) == 0)) return 0;
    if (fs->battle_skill_id >= 0 && !member_has_battle_skill(m, fs->battle_skill_id)) return 0;
    const char *fl = &ui->str_pool[fs->flag_off];
    if (fl[0] != '\0')
    {
        const DialogDb *db = world_get_dialog_db();
        if (db->loaded)
        {
            for (u16 i = 0; i < db->hdr.dialog_count; ++i) (void)i;
        }
        return 0;
    }
    return 1;
}

int party_is_battle_skill_usable(const PartyMemberState *m, int battle_skill_idx)
{
    const UiAssets *ui = world_get_ui();
    if (!m || !ui->loaded || battle_skill_idx < 0 || battle_skill_idx >= (int)ui->hdr.battle_skill_count) return 0;
    const UiBattleSkill *bs = &ui->battle_skills[battle_skill_idx];
    if (bs->req_weapon == 0) return 1;
    int wid_idx = party_get_equipped_item_id(m, 0);
    if (wid_idx < 0) return 0;
    const char *wid = &ui->str_pool[ui->items[wid_idx].id_off];
    if (bs->req_weapon == 1) return (strncmp(wid, "Bat", 3) == 0);
    if (bs->req_weapon == 2) return (strncmp(wid, "Slingshot", 9) == 0);
    return 0;
}

int party_is_unconscious(const PartyMemberState *m)
{
    return m && ((m->ailment_mask & (1u << 13)) != 0 || m->hp <= 0);
}

int party_can_psi_target(const PartyMemberState *m, const UiBattleSkill *bs)
{
    if (!m || !bs) return 0;
    int t_uncon = (bs->traits_mask & 1) != 0;
    int t_incap = (bs->traits_mask & 2) != 0;
    int is_uncon = party_is_unconscious(m);
    int is_incap = is_uncon || ((m->ailment_mask & (1u << 12)) != 0);
    return (!is_uncon || t_uncon) && (!is_incap || t_incap);
}

static int calc_psi_heal_val(const PartyMemberState *caster, const UiBattleSkill *bs, const PartyMemberState *target)
{
    float val = (float)bs->damage_or_heal;
    float var = (float)bs->variance;
    float rnd = (psi_randf() * var) - (var * 0.5f);
    if (bs->value_type == 1) /* fixed */
        val = floorf(val + rnd);
    else if (bs->value_type == 2) /* percentage */
        val = floorf((val * (float)target->hp / 100.0f) + rnd);
    else if (bs->value_type == 3) /* reach_full_percent */
    {
        float to_reach = (val * (float)party_get_stat(target, STAT_MAXHP)) / 100.0f;
        val = floorf((to_reach - (float)target->hp) + rnd);
    }
    else /* normal / guts_based */
    {
        if (bs->value_type == 4) val += (float)(party_get_stat(caster, STAT_GUTS) / 2);
        else if (bs->skill_type == 2) val += (float)(party_get_stat(caster, STAT_IQ) / 5);
        val = floorf(val + rnd);
    }
    if (val <= 0.0f) return 0;
    int iv = (int)lroundf(val);
    return (iv < 1) ? 1 : iv;
}

int party_cast_overworld_psi(PartyMemberState *caster, int battle_skill_idx, int target_slot,
                             char out_msgs[6][128], int *out_msg_count, int *out_sfx_kind)
{
    const UiAssets *ui = world_get_ui();
    *out_msg_count = 0;
    *out_sfx_kind = 0;
    if (!caster || !ui->loaded || battle_skill_idx < 0 || battle_skill_idx >= (int)ui->hdr.battle_skill_count)
        return 0;
    const UiBattleSkill *bs = &ui->battle_skills[battle_skill_idx];
    if (caster->ailment_mask & (1u << 5)) /* forgetful */
    {
        snprintf(out_msgs[0], 128, "%s forgot how to use PSI moves!", caster->nickname);
        *out_msg_count = 1;
        return 0;
    }
    if (caster->pp < (int)bs->pp_cost)
    {
        snprintf(out_msgs[0], 128, "Not enough PP!");
        *out_msg_count = 1;
        return 0;
    }
    caster->pp -= (int)bs->pp_cost;

    int start = (target_slot < 0) ? 0 : target_slot;
    int end   = (target_slot < 0) ? g_party_count : (target_slot + 1);
    for (int ti = start; ti < end && *out_msg_count < 6; ++ti)
    {
        PartyMemberState *tgt = party_get_member_mut(ti);
        if (!tgt || (target_slot < 0 && !party_can_psi_target(tgt, bs))) continue;

        if (bs->damage_or_heal > 0 && bs->status_heal_mask == 0) /* Lifeup */
        {
            *out_sfx_kind = 1;
            int old_hp = tgt->hp;
            int new_hp = old_hp + calc_psi_heal_val(caster, bs, tgt);
            int mhp = party_get_stat(tgt, STAT_MAXHP);
            if (new_hp >= mhp)
            {
                tgt->hp = mhp;
                snprintf(out_msgs[(*out_msg_count)++], 128, "%s's HP was maxed out!", tgt->nickname);
            }
            else
            {
                tgt->hp = new_hp;
                snprintf(out_msgs[(*out_msg_count)++], 128, "%s recovered %d HP!", tgt->nickname, new_hp - old_hp);
            }
        }
        else if (bs->status_heal_mask != 0) /* Healing */
        {
            *out_sfx_kind = 2;
            int was_uncon = party_is_unconscious(tgt);
            int healed = 0, last_b = -1;
            int limit = (bs->status_amount_healed == 255) ? 99 : (int)bs->status_amount_healed;
            for (int b = 0; b < STATUS_AIL_COUNT; ++b)
            {
                if ((bs->status_heal_mask & (1u << b)) && (tgt->ailment_mask & (1u << b)))
                {
                    tgt->ailment_mask &= (u16)~(1u << b);
                    ++healed;
                    last_b = b;
                    if (limit > 0 && healed >= limit) break;
                }
            }
            if (was_uncon && !party_is_unconscious(tgt) && (bs->traits_mask & 4))
            {
                int add = calc_psi_heal_val(caster, bs, tgt);
                int mhp = party_get_stat(tgt, STAT_MAXHP);
                tgt->hp += add;
                if (tgt->hp > mhp) tgt->hp = mhp;
            }
            if (healed == 1 && last_b >= 0)
                snprintf(out_msgs[(*out_msg_count)++], 128, "%s was healed!", tgt->nickname);
            else
                snprintf(out_msgs[(*out_msg_count)++], 128, "%s was healed of all statuses!", tgt->nickname);
        }
    }
    return 1;
}

u32 party_get_cash(void) { return g_cash; }
void party_set_cash(u32 cash) { g_cash = cash; }
u32 party_get_bank(void) { return g_bank; }
void party_set_bank(u32 bank) { g_bank = bank; }
GameSettings *party_settings(void) { return &g_settings; }

float party_get_text_step(void)
{
    static const float speeds[3] = {0.02f, 0.028f, 0.035f};
    int idx = g_settings.text_speed;
    if (idx < 0 || idx > 2) idx = 0;
    return speeds[idx];
}

int party_should_show_prompt(int prompt_kind)
{
    if (prompt_kind == 0) return 0;
    if (g_settings.button_prompts == 0) return 1;
    if (g_settings.button_prompts == 1) return prompt_kind == 2 || prompt_kind == 3; /* Objects + Presents */
    if (g_settings.button_prompts == 2) return prompt_kind == 1;                     /* NPCs */
    return 0;
}

InvSlot *party_get_raw_key_items(int *out_count)
{
    if (out_count) *out_count = g_key_count;
    return g_key_items;
}
void party_set_raw_key_count(int count) { g_key_count = (count < 0) ? 0 : ((count > MAX_KEY_SLOTS) ? MAX_KEY_SLOTS : count); }
void party_set_raw_count(int count) { g_party_count = (count < 1) ? 1 : ((count > MAX_PARTY_MEMBERS) ? MAX_PARTY_MEMBERS : count); }