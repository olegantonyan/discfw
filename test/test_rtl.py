import os
import shutil
import subprocess
import tempfile

import pytest

from harness.media import tone
from harness.stack import build_database
from harness.util import until
from test_hid import KEY_ENTER, Keys

pytestmark = pytest.mark.ui

# A long title that starts with letters down to the baseline and ends with yods, which stay in the upper half of the line.
HEBREW_LONG = "ש" * 24 + "י" * 90
LATIN_LONG = "W" * 24 + "'" * 90
SONGS = {
    "he": ("שלום 2001-2005", "זמר", "תקליט"),
    "en": ("Hello 2001-2005", "Singer", "Record"),
    "ar": ("سلام ١٢٣", "مغن", "ألبوم"),
    "he-long": (HEBREW_LONG, "זמר", "תקליט"),
    "en-long": (LATIN_LONG, "Singer", "Record"),
}
LRC = "[00:00.00]שלום!\n[00:00.00]Hello!\n[00:02.00]סוף\n"
ARABIC = "سَلَام بيروت"


@pytest.fixture(scope="module")
def library():
    root = tempfile.mkdtemp(prefix="dt.", dir="/tmp")
    music = os.path.join(root, "music")
    for i, (key, (title, artist, album)) in enumerate(SONGS.items()):
        tone(f"{music}/{key}/{key}.flac", freq=300 + 50 * i,
             tags={"title": title, "artist": artist, "album": album, "album_artist": artist, "track": "1"})
    with open(f"{music}/he/he.lrc", "w") as f:
        f.write(LRC)
    yield {"music": music, "db": build_database(music, root)}
    shutil.rmtree(root, ignore_errors=True)


@pytest.fixture
def start(make_stack, library):
    return lambda marquee="off", **options: make_stack(**library, settings={"ui.marquee": marquee}, **options)


class Picture:
    def __init__(self, ui, name):
        path = ui.shot(name)
        self.w = self.h = 360
        self.px = subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "gray", "-"],
                                 check=True, capture_output=True).stdout
        assert len(self.px) == self.w * self.h

    def columns(self, x0, x1, y0, y1):
        return [x for x in range(x0, x1) if any(self.px[y * self.w + x] > 110 for y in range(y0, y1))]


def play(stack, key):
    stack.ui.folder(f"{stack.music}/{key}")
    stack.ui.row(0)
    stack.ui.wait_nav("nowplaying")
    stack.mpd.cmd("pause 1")


def label(ui, text):
    for line in ui.dump():
        if line.endswith(f" text={text}") and " invisible" not in line:
            x, y = line.split(",")[0].split(" ")[-1], line.split(",")[1].split(" ")[0]
            w, h = line.split(",")[1].split(" ")[1].split("x")
            return int(x), int(y), int(w), int(h)
    raise AssertionError(f"no label {text!r}")


def runs(columns):
    """Widths of the letters, from left to right."""
    out = []
    for i, x in enumerate(columns):
        if i and x - columns[i - 1] == 1:
            out[-1] += 1
        else:
            out.append(1)
    return out


def starts_with_its_first_letters(ui, text, name):
    """The first letters reach the baseline, the last ones leave the lower half of the line empty."""
    x, y, w, h = label(ui, text)
    pic = Picture(ui, name)
    low = pic.columns(max(x, 0), min(x + w, 360), y + h * 2 // 3, y + h * 4 // 5)
    return len(low) > 80


def test_rows_of_every_language_start_at_the_left(start):
    stack = start()
    ui = stack.ui
    ui.goto("library")
    ui.tap_row("Songs")
    rows = ui.rows()
    for key in ("he", "en", "ar"):
        ui.row(rows.index(SONGS[key][0]), "")
        pic = Picture(ui, f"songs-{key}")
        for text in (SONGS[key][0], f"{SONGS[key][1]} · {SONGS[key][2]}"):
            x, y, w, h = label(ui, text)
            first = pic.columns(x, x + w, y, y + h)[0]
            assert first - x <= 4, text


def test_year_range_reads_the_same_in_a_hebrew_title(start):
    ui = start().ui
    ui.goto("library")
    ui.tap_row("Songs")
    pic = Picture(ui, "songs")
    letters = {}
    for key in ("he", "en"):
        x, y, w, h = label(ui, SONGS[key][0])
        letters[key] = runs(pic.columns(x, x + w, y, y + h))
    digits = len("2001-2005")
    assert letters["he"][:digits] == letters["en"][-digits:]


@pytest.mark.parametrize("key", ["he-long", "en-long"])
def test_long_title_scrolls_from_its_start(start, key):
    stack = start("all")
    ui = stack.ui
    play(stack, key)
    assert starts_with_its_first_letters(ui, SONGS[key][0], "now-playing")


@pytest.mark.parametrize("key", ["he-long", "en-long"])
def test_hold_and_drag_starts_at_the_first_letters(start, key):
    stack = start()
    ui = stack.ui
    ui.goto("library")
    ui.tap_row("Songs")
    text = SONGS[key][0]
    r = ui.row(ui.rows().index(text), "")
    dx = 16 if key == "he-long" else -16
    ui.holddrag(180, r["y"], 180 + dx, r["y"], 700)
    assert starts_with_its_first_letters(ui, text, "dragged")
    for _ in range(6):
        ui.holddrag(180 - 8 * dx, r["y"], 180 + 8 * dx, r["y"], 450)
    assert not starts_with_its_first_letters(ui, text, "dragged-to-the-end")


def test_lyrics_keep_a_translation_apart(start):
    stack = start()
    ui = stack.ui
    play(stack, "he")
    stack.mpd.cmd("seekcur 0.5")
    ui.tap(180, 150)
    ui.swipe(240, 150, 120, 150)
    ui.wait(lambda s: s["cvpage"] == 1, what="lyrics page")
    x, y, w, h = label(ui, "שלום!\\nHello!")
    pic = Picture(ui, "lyrics")
    original = runs(pic.columns(x, x + w, y, y + h // 2))
    translation = runs(pic.columns(x, x + w, y + h // 2, y + h))
    assert original[0] <= 4 < original[-1]
    assert translation[-1] <= 4 < translation[0]


@pytest.fixture
def arabic_playlist(start):
    stack = start()
    path = f"{stack.data}/mpd/playlists"
    with open(f"{path}/{ARABIC}.m3u", "w") as f:
        f.write("he/he.flac\n")
    stack.ui.goto("playlists")
    until(lambda: ARABIC in (stack.ui.rows().texts()), "the playlist")
    stack.ui.hold_row(ARABIC)
    stack.ui.tap_row("Rename")
    return stack


def test_rename_keeps_plain_arabic_letters(arabic_playlist):
    kbd = Keys(arabic_playlist.ui)
    kbd.type("1")
    kbd.press(KEY_ENTER)
    names = until(lambda: [n for n in arabic_playlist.mpd.playlists() if n != ARABIC], "the new name")
    assert names[0].endswith("بيروت1")
    assert not [c for c in names[0] if c >= "\ufb50"]


def test_rename_without_a_change_keeps_the_name(arabic_playlist):
    Keys(arabic_playlist.ui).press(KEY_ENTER)
    arabic_playlist.ui.wait_modal("")
    assert arabic_playlist.mpd.playlists() == [ARABIC]
