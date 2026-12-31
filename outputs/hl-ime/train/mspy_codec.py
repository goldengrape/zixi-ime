"""
微软双拼 (Microsoft Shuangpin) 编解码器与双拼专属容错图。
键位映射严格对齐 Rime 官方 `double_pinyin_mspy.schema.yaml`：
- 声母: v=zh, i=ch, u=sh, o=零声母，其余单字母声母保持不变
- 韵母:
  q=iu, w=ia/ua, e=e, r=uan/er, t=ue/ve, y=uai/v(ü), u=u, i=i, o=o/uo, p=un,
  a=a, s=ong/iong, d=uang/iang, f=en, g=eng, h=ang, j=an, k=ao, l=ai, ;=ing,
  z=ei, x=ie, c=iao, v=ui/ve, b=ou, n=in, m=ian
"""

from __future__ import annotations

from collections import defaultdict
from typing import Dict, List, Set, Tuple

MSPY_INITIAL_TO_KEY: Dict[str, str] = {
    "zh": "v", "ch": "i", "sh": "u",
    "b": "b", "p": "p", "m": "m", "f": "f",
    "d": "d", "t": "t", "n": "n", "l": "l",
    "g": "g", "k": "k", "h": "h",
    "j": "j", "q": "q", "x": "x",
    "r": "r", "z": "z", "c": "c", "s": "s",
    "y": "y", "w": "w",
    "": "o",
}

MSPY_KEY_TO_INITIAL: Dict[str, str] = {v: k for k, v in MSPY_INITIAL_TO_KEY.items()}

MSPY_FINAL_TO_KEY: Dict[str, str] = {
    "a": "a", "o": "o", "e": "e", "i": "i", "u": "u", "v": "y",
    "ai": "l", "ei": "z", "ui": "v", "ao": "k", "ou": "b", "iu": "q",
    "ie": "x", "ve": "t", "ue": "t", "er": "r",
    "an": "j", "en": "f", "in": "n", "un": "p", "vn": "p",
    "ang": "h", "eng": "g", "ing": ";", "ong": "s",
    "ia": "w", "ua": "w", "uo": "o",
    "ian": "m", "uan": "r", "van": "r",
    "iang": "d", "uang": "d", "iong": "s",
    "iao": "c", "uai": "y",
}

MSPY_FINAL_ALT_KEYS: Dict[str, List[str]] = {
    "ve": ["t", "v"],
    "ue": ["t", "v"],
}

QWERTY_NEIGHBORS: Dict[str, str] = {
    "q": "wa", "w": "qes", "e": "wrd", "r": "etf", "t": "ryg", "y": "tuh",
    "u": "yij", "i": "uok", "o": "ipl", "p": "o;",
    "a": "qwsz", "s": "awedxz", "d": "serfcx", "f": "drtgvc", "g": "ftyhbv",
    "h": "gyujnb", "j": "huikmn", "k": "jiolm", "l": "kop;", ";": "lp",
    "z": "asx", "x": "zsdc", "c": "xdfv", "v": "cfgb", "b": "vghn",
    "n": "bhjm", "m": "njk",
}

# 微软双拼高频前后鼻音 + 右手高频邻键软纠错（en/eng, eng/ang, an/ang, in/ing, ;/l）
MSPY_FUZZY_FINAL_PAIRS: Dict[str, List[str]] = {
    "f": ["g"], "g": ["f", "h"],
    "j": ["h"], "h": ["j", "g"],
    "n": [";"], ";": ["n", "l"],
    "l": [";"],
    "t": ["v"], "v": ["t"],
}

MSPY_FUZZY_INITIAL_PAIRS: Dict[str, List[str]] = {
    "v": ["z"], "z": ["v"],  # zh <-> z
    "i": ["c"], "c": ["i"],  # ch <-> c
    "u": ["s"], "s": ["u"],  # sh <-> s
}


def split_syllable_initial_final(syl: str) -> Tuple[str, str]:
    for ini in ("zh", "ch", "sh"):
        if syl.startswith(ini):
            return ini, syl[2:]
    if syl and syl[0] in "bpmfdtnlgkhjqxrzcsyw":
        return syl[0], syl[1:]
    return "", syl


def encode_syllable_mspy(syl: str) -> str:
    ini, fin = split_syllable_initial_final(syl)
    return MSPY_INITIAL_TO_KEY[ini] + MSPY_FINAL_TO_KEY[fin]


def encode_syllables_mspy(syllables: List[str]) -> str:
    return "".join(encode_syllable_mspy(s) for s in syllables)


class MicrosoftShuangpinCodec:
    """
    微软双拼核心编解码与容错查找表：
    - exact_map[2-key] -> List[valid_syllable]
    - initial_key_to_syls[1-key] -> List[valid_syllable]
    - typo_map[2-key] -> List[(valid_syllable, penalty)] (非法2码的声韵反打/邻键恢复)
    - fuzzy_map[2-key] -> List[(valid_syllable, penalty)] (合法2码的前后鼻音/平翘舌/邻键/声韵反打软边)
    """

    def __init__(self, valid_syllables: Set[str]):
        self.valid_syllables = valid_syllables
        self.exact_map: Dict[str, List[str]] = defaultdict(list)
        self.initial_key_to_syls: Dict[str, List[str]] = defaultdict(list)
        self.syl_to_mspy: Dict[str, str] = {}

        for syl in sorted(valid_syllables):
            ini, fin = split_syllable_initial_final(syl)
            if ini not in MSPY_INITIAL_TO_KEY or fin not in MSPY_FINAL_TO_KEY:
                continue
            k_ini = MSPY_INITIAL_TO_KEY[ini]
            fin_keys = MSPY_FINAL_ALT_KEYS.get(fin, [MSPY_FINAL_TO_KEY[fin]])
            if ini in ("j", "q", "x", "y") and fin == "u":
                fin_keys = ["u", "y"]

            self.syl_to_mspy[syl] = k_ini + fin_keys[0]
            self.initial_key_to_syls[k_ini].append(syl)

            for kf in fin_keys:
                code = k_ini + kf
                if syl not in self.exact_map[code]:
                    self.exact_map[code].append(syl)

            # 零声母同时兼容 o+韵母 与 a/e 引导（如 oj/aj=an, oa/aa=a, oe/ee=e）
            if ini == "" and syl[0] in ("a", "e"):
                alt_ini = syl[0]
                for kf in fin_keys:
                    alt_code = alt_ini + kf
                    if syl not in self.exact_map[alt_code]:
                        self.exact_map[alt_code].append(syl)

        self.typo_map: Dict[str, List[Tuple[str, float]]] = {}
        self.fuzzy_map: Dict[str, List[Tuple[str, float]]] = defaultdict(list)
        self._build_error_recovery_maps()

    def _build_error_recovery_maps(self) -> None:
        all_keys = "abcdefghijklmnopqrstuvwxyz;"
        for k1 in all_keys:
            for k2 in all_keys:
                code = k1 + k2
                if code in self.exact_map:
                    cands: Dict[str, float] = {}
                    # 1. 前后鼻音 & 韵母邻键模糊 (f<->g, g<->h, j<->h, n<->;, ;<->l)
                    for alt_k2 in MSPY_FUZZY_FINAL_PAIRS.get(k2, []):
                        for syl in self.exact_map.get(k1 + alt_k2, []):
                            if syl not in self.exact_map[code]:
                                cands[syl] = max(cands.get(syl, -99.0), -2.3)
                    # 2. 平翘舌模糊 (v<->z, i<->c, u<->s)
                    for alt_k1 in MSPY_FUZZY_INITIAL_PAIRS.get(k1, []):
                        for syl in self.exact_map.get(alt_k1 + k2, []):
                            if syl not in self.exact_map[code]:
                                cands[syl] = max(cands.get(syl, -99.0), -2.5)
                    # 3. 合法2码的同音节声韵反打软边（如 mx(mie) -> xm(xian)），仅加较强惩罚 -2.7 避免误触发
                    swapped = k2 + k1
                    if swapped != code and swapped in self.exact_map:
                        for syl in self.exact_map[swapped]:
                            if syl not in self.exact_map[code]:
                                cands[syl] = max(cands.get(syl, -99.0), -2.7)
                    if cands:
                        self.fuzzy_map[code] = sorted(cands.items(), key=lambda x: -x[1])[:5]
                    continue

                # 非法双拼 2 码自动恢复
                rec: Dict[str, float] = {}
                swapped = k2 + k1
                if swapped in self.exact_map:
                    for syl in self.exact_map[swapped]:
                        rec[syl] = max(rec.get(syl, -99.0), -1.8)
                for nb in QWERTY_NEIGHBORS.get(k2, ""):
                    if k1 + nb in self.exact_map:
                        for syl in self.exact_map[k1 + nb]:
                            rec[syl] = max(rec.get(syl, -99.0), -2.0)
                for nb in QWERTY_NEIGHBORS.get(k1, ""):
                    if nb + k2 in self.exact_map:
                        for syl in self.exact_map[nb + k2]:
                            rec[syl] = max(rec.get(syl, -99.0), -2.5)
                if rec:
                    self.typo_map[code] = sorted(rec.items(), key=lambda x: -x[1])[:5]

    def get_initial_key(self, syl: str) -> str:
        ini, _ = split_syllable_initial_final(syl)
        return MSPY_INITIAL_TO_KEY[ini]
