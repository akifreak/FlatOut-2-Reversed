#!/usr/bin/env python3
"""Build fo2recomp.bfs, the runtime's own archive, from the game's files: the menus and texts of the recompiled game.

    python3 -I tools/recomp/data/make_recomp_archive.py <game folder> <out folder>

The runtime adds fo2recomp.bfs after the game's archives (guest_runtime.cpp, fo2AddRecompArchive), and the game looks
a file up from its last archive backwards: a file in it takes the place of the game's own. It holds
  - the pad button icons of tools/recomp/data/fo2recomp/fo2recomp.bfs (make_pad_icons.py), as they are;
  - data/scripts/optionsmenu.bed with a "Graphics options" page: the runtime's settings (guest_settings.inc:
    Settings.Visual.Resolution, Fullscreen, Antialiasing, HDTextures, PerformanceOverlay) and the game's texture
    quality and view distance, taken off its "Game options";
  - data/scripts/multiplayermenu.bed and profilesmenu.bed without GameSpy (its servers are gone): LAN only;
  - data/language/languages.bed and languageN.dat with the new texts (English and German, English in the other
    languages) and "Vibration" in place of "Force feedback".
These are the game's own files, edited: they are read from the game folder (filesystem, then patch: the archives in
the order the game adds them; the last one that holds a file gives it) when the runtime is built, not kept here. With
no game folder the pad icons' archive is used as it is.

Language files: a count, then {offset, length} per text (the offset from the start of the file, the length in UTF-16
units without the terminating zero), then the texts. The game reads the count from the file (0x452FC0), so texts can
be appended; languages.bed gives each its number (TRANSLATOR(NAME) in the scripts).
"""
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
# Windows builds its own bfstool in a target folder of its own (the Linux one stays as it is)
BFSTOOL_TARGET = ROOT / "tools/bfstool/target" / ("windows" if sys.platform == "win32" else "")
BFSTOOL = BFSTOOL_TARGET / "release" / ("bfstool-cli.exe" if sys.platform == "win32" else "bfstool-cli")
PAD_ICONS = HERE / "fo2recomp/fo2recomp.bfs"
FORMAT = "bfs2004b"

# The display modes of Settings.Visual.Resolution after "Desktop", in the order of guest_settings.inc (fo2Resolutions).
RESOLUTIONS = [(1280, 720), (1600, 900), (1920, 1080), (1920, 1200), (2560, 1080), (2560, 1440), (2560, 1600),
               (3440, 1440), (3840, 1600), (3840, 2160), (5120, 1440), (5120, 2160)]

# New texts: name, English, German. The ones marked * take effect after a restart (RECOMP_RESTART_HINT).
TEXTS = [
    ("RECOMP_GRAPHICSOPTIONS", "GRAPHICS OPTIONS", "GRAFIKOPTIONEN"),
    ("RECOMP_RESOLUTION", "RESOLUTION *", "AUFLÖSUNG *"),
    ("RECOMP_DESKTOP", "DESKTOP", "DESKTOP"),
    ("RECOMP_FULLSCREEN", "FULLSCREEN", "VOLLBILD"),
    ("RECOMP_ANTIALIASING", "ANTIALIASING *", "KANTENGLÄTTUNG *"),
    ("RECOMP_HDTEXTURES", "HD TEXTURES", "HD-TEXTUREN"),
    ("RECOMP_OVERLAY", "PERFORMANCE OVERLAY", "LEISTUNGSANZEIGE"),
    ("RECOMP_OVERLAY_FPS", "FRAME RATE", "BILDRATE"),
    ("RECOMP_OVERLAY_FULL", "DETAILED", "AUSFÜHRLICH"),
    ("RECOMP_RESTART_HINT", "* TAKES EFFECT AFTER A RESTART", "* WIRKSAM NACH EINEM NEUSTART"),
]
ENGLISH, GERMAN = 0, 2
# Existing texts: "Force feedback" becomes the language's own UI_VIBRATION, its level is named in English and German.
FORCEFEEDBACK, FORCELEVEL, UI_VIBRATION = 843, 844, 1254
VIBRATION_STRENGTH = {ENGLISH: "VIBRATION STRENGTH", GERMAN: "VIBRATIONSSTÄRKE"}

SCRIPTS = ["data/scripts/optionsmenu.bed", "data/scripts/multiplayermenu.bed", "data/scripts/profilesmenu.bed",
           "data/language/languages.bed"]
LANGUAGE = re.compile(r"data/language/language(\d+)\.dat")


def bfstool(*args: object) -> str:
    return subprocess.run([BFSTOOL, *map(str, args)], check=True, capture_output=True, text=True).stdout


def archive_names(archive: Path) -> list[str]:
    names = []
    for line in bfstool("list", "-f", FORMAT, archive).splitlines():
        cells = [cell.strip() for cell in line.split("|")]
        if len(cells) > 6 and cells[6].startswith("data/"):
            names.append(cells[6])
    return names


def game_archives(game: Path) -> list[Path]:
    """The game's archives in the order it adds them: the lists "filesystem", then "patch"."""
    archives = []
    for listing in ("filesystem", "patch"):
        path = game / listing
        if path.exists():
            for name in path.read_text(errors="replace").split():
                if (game / name).exists():
                    archives.append(game / name)
    return archives


def extract_game_files(game: Path, stage: Path) -> list[str]:
    """The files this archive changes, each from the last of the game's archives that holds it."""
    source: dict[str, Path] = {}
    for archive in game_archives(game):
        for name in archive_names(archive):
            if name in SCRIPTS or LANGUAGE.fullmatch(name):
                source[name] = archive
    missing = [name for name in SCRIPTS if name not in source]
    if missing:
        raise SystemExit(f"{game}: no {', '.join(missing)} in the game's archives")
    for archive in dict.fromkeys(source.values()):
        only = [arg for name, a in source.items() if a == archive for arg in ("--only", name)]
        bfstool("extract", "-f", FORMAT, *only, archive, stage)
    return sorted(source)


def replace(text: str, old: str, new: str, what: str) -> str:
    if text.count(old) != 1:
        raise SystemExit(f"{what}: {old[:60]!r} found {text.count(old)} times, not once (another version of the game?)")
    return text.replace(old, new)


def edit_script(path: Path, edit) -> None:
    """The scripts have CRLF line ends and Latin-1 text: edited with LF, written back with CRLF."""
    text = path.read_bytes().decode("latin-1").replace("\r\n", "\n")
    path.write_bytes(edit(text).replace("\n", "\r\n").encode("latin-1"))


def options_menu(text: str) -> str:
    what = "optionsmenu.bed"
    # texture quality and view distance go to the graphics page
    game_pc = re.search(r"local options_game_pc = \{\n(.*?)\n\}\n", text, re.S)
    if not game_pc:
        raise SystemExit(f"{what}: no options_game_pc")
    lines = game_pc.group(1).split("\n")
    texture = next(line for line in lines if 'setting="TextureQuality"' in line)
    view = next(line for line in lines if 'setting="Visibility"' in line)
    kept = [line for line in lines if line not in (texture, view)]
    kept = [re.sub(r"^\t\[\d+\]", f"\t[{i + 1}]", line) for i, line in enumerate(kept)]
    resolutions = ", ".join(["TRANSLATOR(RECOMP_DESKTOP)"] + [f'L"{w} x {h}"' for w, h in RESOLUTIONS])
    off_on = "{ TRANSLATOR(OPTIONS_OFF), TRANSLATOR(OPTIONS_ON) }"
    graphics = [
        "--// The recompiled game's graphics options (tools/recomp/data/make_recomp_archive.py). Resolution, Fullscreen,",
        "--// Antialiasing, HDTextures and PerformanceOverlay are the runtime's own settings (guest_settings.inc).",
        "local options_graphics = {",
        f'\t[1] = {{ title=TRANSLATOR(RECOMP_RESOLUTION), type=TYPE_VALUE, category="Visual", setting="Resolution", data = {{ {resolutions} }} }},',
        f'\t[2] = {{ title=TRANSLATOR(RECOMP_FULLSCREEN), type=TYPE_VALUE, category="Visual", setting="Fullscreen", data = {off_on} }},',
        '\t[3] = { title=TRANSLATOR(RECOMP_ANTIALIASING), type=TYPE_VALUE, category="Visual", setting="Antialiasing", data = { TRANSLATOR(OPTIONS_OFF), L"2x", L"4x", L"8x" } },',
        f'\t[4] = {{ title=TRANSLATOR(RECOMP_HDTEXTURES), type=TYPE_VALUE, category="Visual", setting="HDTextures", data = {off_on} }},',
        re.sub(r"^\t\[\d+\]", "\t[5]", texture),
        re.sub(r"^\t\[\d+\]", "\t[6]", view),
        '\t[7] = { title=TRANSLATOR(RECOMP_OVERLAY), type=TYPE_VALUE, category="Visual", setting="PerformanceOverlay", data = { TRANSLATOR(OPTIONS_OFF), TRANSLATOR(RECOMP_OVERLAY_FPS), TRANSLATOR(RECOMP_OVERLAY_FULL) } },',
        "}",
    ]
    text = text.replace(game_pc.group(0), "local options_game_pc = {\n" + "\n".join(kept) + "\n}\n\n" + "\n".join(graphics) + "\n")
    # PC: game, graphics, sound, controller, controls (the consoles keep their three)
    text = replace(text, """		self.defaultitems[3]=MENUITEM(TRANSLATOR(ICON_OPTIONS_CONTROLLEROPTIONS),function() set_focus(3) end,ICON(self,"icon_controller_options"))
		self.defaultitems[4]=MENUITEM(TRANSLATOR(ICON_OPTIONS_CONFIGURECONTROLS),function() set_focus(4) end,ICON(self,"icon_controller_options"))


		options[3]=options_controller
		options[4]=key_config
""", """		self.defaultitems[2]=MENUITEM(TRANSLATOR(RECOMP_GRAPHICSOPTIONS),function() set_focus(2) end,ICON(self,"icon_options"))
		self.defaultitems[3]=MENUITEM(TRANSLATOR(ICON_OPTIONS_SOUNDOPTIONS),function() set_focus(3) end,ICON(self,"icon_sound_options"))
		self.defaultitems[4]=MENUITEM(TRANSLATOR(ICON_OPTIONS_CONTROLLEROPTIONS),function() set_focus(4) end,ICON(self,"icon_controller_options"))
		self.defaultitems[5]=MENUITEM(TRANSLATOR(ICON_OPTIONS_CONFIGURECONTROLS),function() set_focus(5) end,ICON(self,"icon_controller_options"))


		options[2]=options_graphics
		options[3]=options_sound
		options[4]=options_controller
		options[5]=key_config
""", what)
    # the note under the graphics page: resolution and antialiasing take effect after a restart
    text = replace(text, """	local input=InputHandler{Name="inputhandler"}
""", """	local input=InputHandler{Name="inputhandler"}

	if PC then
		StaticText{Name="graphics_hint",Title=TRANSLATOR(RECOMP_RESTART_HINT),Position=POS(255+8*7,80+26*7+4),Align=FONTF_RIGHT,Font=fontsmall(),Color=GetPaletteColor(34)}:SetAlpha(0)
	end
""", what)
    text = replace(text, """		for k,v in ipairs(options) do
			if k == newbutton then
				show_options(v)
			else
				hide_options(v)
			end
		end
""", """		for k,v in ipairs(options) do
			if k == newbutton then
				show_options(v)
			else
				hide_options(v)
			end
		end

		if PC then
			local hint=W("graphics_hint")
			if hint then
				local alpha=0
				if newbutton == 2 then
					alpha=1
				end
				hint.handle=AnimateWindowAlpha(hint,hint:GetAlpha(),alpha,0.2,0.0,hint.handle)
			end
		end
""", what)
    return text


def multiplayer_menu(text: str) -> str:
    # "Online" (GameSpy) out of the multiplayer menu: party mode and LAN stay
    text, count = re.subn(r"\n\t\tMENUITEM\(TRANSLATOR\(ICON_MULTIPLAYER_PC\),[^\n]*MPMODE_GAMESPY[^\n]*", "", text)
    if count != 1:
        raise SystemExit(f"multiplayermenu.bed: the GameSpy item found {count} times, not once")
    return text


def profiles_menu(text: str) -> str:
    # -host / -join on the command line: always a LAN game (it was GameSpy without -lan)
    return replace(text, """			if CommandLine["-lan"] then
				MultiplayerMode = MPMODE_LAN
				ProfileLoad(slot,entermenu("menu_lan_modeselect"),entermenu("menu_profiles"))
			else
				MultiplayerMode = MPMODE_GAMESPY
				ProfileLoad(slot,entermenu("menu_multiplayer_gamespy_checkavailability"),entermenu("menu_profiles"))
			end
""", """			MultiplayerMode = MPMODE_LAN
			ProfileLoad(slot,entermenu("menu_lan_modeselect"),entermenu("menu_profiles"))
""", "profilesmenu.bed")


def languages_bed(text: str, first: int) -> str:
    numbers = [int(n) for n in re.findall(r"^\w+ = (\d+)\s*$", text, re.M)]
    if max(numbers) + 1 != first:
        raise SystemExit(f"languages.bed: the last text is {max(numbers)}, the language files hold {first}")
    lines = [f"{name} = {first + i}" for i, (name, _, _) in enumerate(TEXTS)]
    return text.rstrip("\n") + "\n" + "\n".join(lines) + "\n"


def read_language(path: Path) -> list[str]:
    data = path.read_bytes()
    if len(data) < 4:
        raise ValueError(f"{path}: missing language text count")
    count, = struct.unpack_from("<I", data)
    body_start = 4 + 8 * count
    if body_start > len(data):
        raise ValueError(f"{path}: truncated language offset table")
    texts = []
    for i in range(count):
        offset, length = struct.unpack_from("<II", data, 4 + 8 * i)
        end = offset + 2 * length
        if offset < body_start or end > len(data):
            raise ValueError(f"{path}: language text {i} outside the string table")
        texts.append(data[offset:end].decode("utf-16-le"))
    return texts


def encode_language(texts: list[str]) -> bytes:
    data = bytearray(4 + 8 * len(texts))
    struct.pack_into("<I", data, 0, len(texts))
    for i, text in enumerate(texts):
        encoded = text.encode("utf-16-le")
        struct.pack_into("<II", data, 4 + 8 * i, len(data), len(encoded) // 2)
        data.extend(encoded)
        data.extend(b"\0\0")
    return bytes(data)


def language_file(path: Path, language: int) -> int:
    texts = read_language(path)
    count = len(texts)
    if count <= max(FORCEFEEDBACK, FORCELEVEL, UI_VIBRATION):
        raise ValueError(f"{path}: missing vibration settings in language table")
    texts[FORCEFEEDBACK] = texts[UI_VIBRATION]
    if language in VIBRATION_STRENGTH:
        texts[FORCELEVEL] = VIBRATION_STRENGTH[language]
    texts += [german if language == GERMAN else english for _, english, german in TEXTS]
    path.write_bytes(encode_language(texts))
    return count


def build_archive(game: Path, archive: Path) -> str:
    if not game_archives(game):
        shutil.copyfile(PAD_ICONS, archive)
        return f"no game in {game}, the pad icons only (the game's own menus and texts)"
    if not BFSTOOL.exists():
        subprocess.run(["cargo", "build", "--release", "--target-dir", str(BFSTOOL_TARGET)],
                       cwd=ROOT / "tools/bfstool", check=True)
    with tempfile.TemporaryDirectory() as temp:
        stage = Path(temp) / "stage"
        bfstool("extract", "-f", FORMAT, PAD_ICONS, stage)
        names = extract_game_files(game, stage)
        edit_script(stage / "data/scripts/optionsmenu.bed", options_menu)
        edit_script(stage / "data/scripts/multiplayermenu.bed", multiplayer_menu)
        edit_script(stage / "data/scripts/profilesmenu.bed", profiles_menu)
        counts = {language_file(stage / name, int(LANGUAGE.fullmatch(name).group(1)))
                  for name in names if LANGUAGE.fullmatch(name)}
        if len(counts) != 1:
            raise SystemExit(f"the language files hold different numbers of texts: {sorted(counts)}")
        edit_script(stage / "data/language/languages.bed", lambda text: languages_bed(text, counts.pop()))
        bfstool("archive", "-f", FORMAT, stage, archive)
    return f"{len(names)} files of {game.name} edited, the pad icons, {archive.stat().st_size} bytes"


def publish_archive(game: Path, out: Path) -> None:
    out.mkdir(parents=True, exist_ok=True)
    archive = out / "fo2recomp.bfs"
    # Build on the destination filesystem. A failed edit or pack must leave
    # the last working archive intact, even if the packer wrote a partial file.
    with tempfile.TemporaryDirectory(dir=out) as work:
        candidate = Path(work) / archive.name
        summary = build_archive(game, candidate)
        if archive.is_file() and candidate.read_bytes() == archive.read_bytes():
            summary += " (unchanged)"
        else:
            candidate.replace(archive)
    print(f"{archive}: {summary}")


def main() -> None:
    if len(sys.argv) != 3:
        raise SystemExit(__doc__.split("\n\n")[1])
    publish_archive(Path(sys.argv[1]), Path(sys.argv[2]))


if __name__ == "__main__":
    main()
