#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""The interface's words (engine/venetium_symbian/shell/vs_strings.h).

In the code they are English: L("..."). Their translations are
engine/venetium_symbian/l10n/<language>.strings, Venetium for iOS's own files with
what names iOS changed: "English" = "translation"; one a line.

    make-l10n.py import DIR   the iOS port's app/l10n into l10n/, changed
    make-l10n.py check        strings of the code that no language has, and strays
    make-l10n.py              shell/vs_l10n.inc, what the engine has of them
"""
import glob, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(ROOT, "engine", "venetium_symbian")
L10N = os.path.join(ENGINE, "l10n")
LINE = re.compile(r'^"((?:[^"\\]|\\.)*)" = "((?:[^"\\]|\\.)*)";', re.M)
OLD = "Venetium is Chromium — the engine of Chrome — running on iOS 5 and later."
NEW = "Venetium is Chromium — the engine of Chrome — running on Symbian Anna and Belle."
# "on iOS 5 and later", as each language has it.
SYSTEMS = {
    "ar": ("iOS 5 والإصدارات الأحدث", "Symbian Anna و Belle"), "be": ("iOS 5 і навейшых версіях", "Symbian Anna і Belle"),
    "bg": ("iOS 5 и по-нови версии", "Symbian Anna и Belle"), "cs": ("iOS 5 a novějších", "Symbian Anna a Belle"),
    "de": ("iOS 5 und höher", "Symbian Anna und Belle"), "el": ("iOS 5 και νεότερες εκδόσεις", "Symbian Anna και Belle"),
    "en": ("iOS 5 and later", "Symbian Anna and Belle"), "es": ("iOS 5 y versiones posteriores", "Symbian Anna y Belle"),
    "fa": ("iOS 5 و بالاتر", "Symbian Anna و Belle"), "fr": ("iOS 5 et versions ultérieures", "Symbian Anna et Belle"),
    "he": ("iOS 5 ואילך", "Symbian Anna ו-Belle"), "hi": ("iOS 5 और उसके बाद के वर्शन", "Symbian Anna और Belle"),
    "hu": ("iOS 5-ön és újabb rendszereken", "Symbian Anna és Belle rendszeren"), "id": ("iOS 5 dan versi lebih baru", "Symbian Anna dan Belle"),
    "it": ("iOS 5 e versioni successive", "Symbian Anna e Belle"), "ja": ("iOS 5 以降", "Symbian Anna と Belle "),
    "kk": ("iOS 5 және одан жаңа нұсқаларда", "Symbian Anna және Belle жүйелерінде"), "ko": ("iOS 5 이상에서", "Symbian Anna 및 Belle에서"),
    "nl": ("iOS 5 en hoger", "Symbian Anna en Belle"), "pl": ("iOS 5 i nowszych", "Symbian Anna i Belle"),
    "pt": ("no iOS 5 e posteriores", "no Symbian Anna e Belle"), "ro": ("iOS 5 și versiunile ulterioare", "Symbian Anna și Belle"),
    "ru": ("iOS 5 и новее", "Symbian Anna и Belle"), "th": ("iOS 5 ขึ้นไป", "Symbian Anna และ Belle"),
    "tr": ("iOS 5 ve sonraki sürümlerde", "Symbian Anna ve Belle'de"), "uk": ("iOS 5 і новіших версіях", "Symbian Anna і Belle"),
    "uz": ("iOS 5 va undan yangi versiyalarda", "Symbian Anna va Belle’da"), "vi": ("iOS 5 trở lên", "Symbian Anna và Belle"),
    "zh-Hans": ("iOS 5 及更高版本", "Symbian Anna 和 Belle "), "zh-Hant": ("iOS 5 以上版本", "Symbian Anna 和 Belle "),
}
# What a phone with Symbian asks for beside.
EXIT = {
    "ar": "خروج", "be": "Выйсці", "bg": "Изход", "cs": "Ukončit", "de": "Beenden", "el": "Έξοδος", "en": "Exit", "es": "Salir", "fa": "خروج",
    "fr": "Quitter", "he": "יציאה", "hi": "बाहर निकलें", "hu": "Kilépés", "id": "Keluar", "it": "Esci", "ja": "終了", "kk": "Шығу", "ko": "종료",
    "nl": "Afsluiten", "pl": "Zakończ", "pt": "Sair", "ro": "Ieșire", "ru": "Выход", "th": "ออก", "tr": "Çıkış", "uk": "Вийти", "uz": "Chiqish",
    "vi": "Thoát", "zh-Hans": "退出", "zh-Hant": "結束",
}
GONE = ["The JIT is unavailable: this jailbreak does not let an app run the code it generates.",
        "The camera is switched off for Venetium in the device’s settings (Privacy)",
        "The microphone is switched off for Venetium in the device’s settings (Privacy)",
        "This site wants to use the camera and the microphone.", "This site wants to use the camera.", "This site wants to use the microphone.",
        "Allow", "Don’t allow"]


def read(path):
    with open(path, encoding="utf-8") as f:
        return LINE.findall(f.read())


def import_(source):
    for path in sorted(glob.glob(os.path.join(source, "*.strings"))):
        code = os.path.basename(path)[:-8]
        old, new = SYSTEMS[code]
        out = {}
        for key, text in read(path):
            if key in GONE:
                continue
            if key == OLD:
                if old not in text:
                    sys.exit("%s: no %r in %r" % (code, old, text))
                out[NEW] = text.replace(old, new)
                continue
            out[key.replace("iOS", "Symbian")] = text.replace("iOS", "Symbian") if "iOS" in key else text
        out["Exit"] = EXIT[code]
        # (Words of this port alone, the updates' for one, are in its files only.)
        for key, text in read(os.path.join(L10N, code + ".strings")):
            out.setdefault(key, text)
        with open(os.path.join(L10N, code + ".strings"), "w", encoding="utf-8", newline="\n") as f:
            f.write("/* Venetium for Symbian: %s (tools/make-l10n.py). */\n" % code)
            for key in sorted(out, key=str.lower):
                f.write('"%s" = "%s";\n' % (key, out[key]))


def languages():
    return {os.path.basename(p)[:-8]: dict(read(p)) for p in sorted(glob.glob(os.path.join(L10N, "*.strings")))}


def check():
    used = set()
    for path in glob.glob(os.path.join(ENGINE, "shell", "*.cc")):
        with open(path, encoding="utf-8") as f:
            text = f.read()
        for call in re.findall(r'\b(?:L|T|Phrase)\(\s*((?:"(?:[^"\\\n]|\\.)*"\s*)+)', text):
            used.add("".join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', call)))
    bad = 0
    for code, words in languages().items():
        for key in sorted(used - set(words)):
            print("%s has no %r" % (code, key)); bad += 1
    for key in sorted(set(languages()["en"]) - used):
        print("not in the code: %r" % key)
    print("%d strings in the code, %d languages, %d missing" % (len(used), len(languages()), bad))
    return bad


def make():
    words = languages()
    keys = sorted(words["en"])
    def text(s):
        return '"%s\\0"' % s
    with open(os.path.join(ENGINE, "shell", "vs_l10n.inc"), "w", encoding="utf-8", newline="\n") as f:
        f.write("// Made by tools/make-l10n.py from l10n/*.strings.\n")
        f.write("constexpr int kWordCount = %d;\nconstexpr char kKeys[] =\n%s;\n" % (len(keys), "\n".join(text(k) for k in keys)))
        for code, w in words.items():
            f.write("constexpr char kWords_%s[] =\n%s;\n" % (code.replace("-", "_"), "\n".join(text(w.get(k, k)) for k in keys)))
        f.write("struct Words { const char* code; const char* words; };\nconstexpr Words kWords[] = {\n")
        for code in words:
            f.write('    {"%s", kWords_%s},\n' % (code, code.replace("-", "_")))
        f.write("};\n")


if len(sys.argv) > 2 and sys.argv[1] == "import":
    import_(sys.argv[2])
    make()
elif len(sys.argv) > 1 and sys.argv[1] == "check":
    sys.exit(1 if check() else 0)
else:
    make()
