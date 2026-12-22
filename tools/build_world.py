from encore_pak.build_dialog import DialogRegistry
from encore_pak.build_map import build_map_pak
from encore_pak.build_ninten import build_ninten_pak
from encore_pak.build_ui import build_ui_pak
from encore_pak.constants import ENCORE_ROOT, OUT_DIR, slugify_map
from encore_pak.godot_parse import get_scene_player_offset
from encore_pak.build_ui import parse_yaml_doc


def build_all():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    build_ui_pak()
    build_ninten_pak()

    dlg_reg = DialogRegistry()
    tileset_cache = {}
    img_cache = {}
    prefab_cache = {}
    npc_anim_cache = {}

    scenes = sorted((ENCORE_ROOT / "Maps" / "podunk").glob("*.tscn"))
    player_offsets = {slugify_map(tp.name): get_scene_player_offset(tp) for tp in scenes}
    for tp in scenes:
        build_map_pak(tp, slugify_map(tp.name), tileset_cache, img_cache,
                      player_offsets, dlg_reg, prefab_cache, npc_anim_cache)
    
    for ip in sorted((ENCORE_ROOT / "Data" / "Items").glob("*.yaml")):
        id_dlg = str(parse_yaml_doc(ip).get("dialog", "")).strip()
        if id_dlg:
            dlg_reg.register_dialog(id_dlg)
    for def_dlg in ("ItemDialogue/presentcheck", "ItemDialogue/presentfull", "ItemDialogue/presentempty",
                    "ItemDialogue/itemcheck", "ItemDialogue/itemfull"):
        dlg_reg.register_dialog(def_dlg)

    dlg_reg.write_pak()


if __name__ == "__main__":
    build_all()