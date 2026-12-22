import re
from pathlib import Path

ENCORE_ROOT = Path(r"D:\psp-projects\MOTHER-Encore-Source-Code")
OUT_DIR = Path(r"D:\psp-projects\encore-psp\maps")

NINT_MAGIC = 0x544E494E  # 'NINT'
NINT_VERSION = 2

WRLD_MAGIC = 0x444C5257  # 'WRLD'
WRLD_VERSION = 6

UI_MAGIC = 0x4B504955    # 'UIPK'
UI_VERSION = 5

DLG_MAGIC = 0x50474C44   # 'DLGP'
DLG_VERSION = 2

MAX_ANIM_FRAMES = 16
PLAYER_COLLISION_MASK = 4353
SKIP_ANCESTORS = ("Zoo Fixed", "Zoo Opened Flag", "Zoo Freed Flag", "DoorBlock", "Poltergeist")

SURFACE_IDS = {
    "grass": 0,
    "wood": 1,
    "stone": 2,
    "soil": 3,
    "sand": 4,
    "metal": 5,
    "water": 6,
    "cave": 7,
}

MAP_DEFAULT_SURFACE = {
    "podunk": "grass",
    "hospital": "stone",
    "xx_cave": "cave",
    "catacombs": "cave",
}

MAP_BGM_DEFAULT = {
    "podunk": "pollyanna.mp3",
    "nintens_house": "house.mp3",
    "hospital": "hospital.mp3",
    "hotel": "hotel.mp3",
    "healers_house": "house.mp3",
    "mayors_office": "house.mp3",
    "burger_shop": "house.mp3",
    "dept_store": "house.mp3",
    "church": "house.mp3",
    "zoo_office": "house.mp3",
    "xx_cave": "cave.mp3",
    "catacombs": "cave.mp3",
}

VOICE_NAME_TO_ID = {
    "kid": 1,
    "female": 2,
    "adult": 3,
    "robot": 4,
    "shy": 5,
    "strange": 6,
}

MENU_FLAVOR_MAP = {
    (243, 242, 244): (162, 240, 248),
    (191, 180, 205): (140, 175, 240),
    (122, 108, 134): (123, 139, 204),
    ( 20,  17,  23): ( 49,  19,   5),
    (186,  83, 228): (209, 182,  33),
    (214, 206, 223): (163, 217, 236),
    ( 51,  41,  67): ( 60,  27,  20),
    (180,  45,  45): ( 57, 191,   3),
}


def slugify_map(name_or_rel: str) -> str:
    base = Path(name_or_rel).stem.lower()
    base = base.replace("'", "")
    base = re.sub(r"[^a-z0-9]+", "_", base).strip("_")
    return base