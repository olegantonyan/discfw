import os
import shutil
import subprocess
import tempfile

import pytest

from harness.clients import Mpd, quote
from harness.media import tone
from harness.stack import MPD_CONF, proc_env

SONGS = {
    "Xfade/1-01.flac": ("Xfade", "X Band", "1", "1"),
    "Xfade/1-02.flac": ("Xfade", "X Band", "1", "2"),
    "Xfade/1-03.flac": ("Xfade", "X Band", "1", "3"),
    "Xfade/2-01.flac": ("Xfade", "X Band", "2", "1"),
    "Z/1-02.flac": ("Xfade", "Z Band", "1", "2"),
    "Other/03.flac": ("Other", "X Band", "", "3"),
}
XFADE_S = 2
SEEK_S = 15


@pytest.fixture(scope="module")
def music():
    root = tempfile.mkdtemp(prefix="dt.", dir="/tmp")
    for i, (path, (album, albumartist, disc, track)) in enumerate(SONGS.items()):
        tone(os.path.join(root, path), seconds=21, freq=300 + 50 * i,
             tags={"title": path, "album": album, "album_artist": albumartist, "disc": disc, "track": track})
    yield root
    shutil.rmtree(root, ignore_errors=True)


@pytest.fixture
def mpd(music):
    work = tempfile.mkdtemp(prefix="dt.", dir="/tmp")
    for d in ("run", "data/mpd/playlists", "logs"):
        os.makedirs(os.path.join(work, d))
    conf = os.path.join(work, "mpd.conf")
    with open(conf, "w") as f:
        f.write(MPD_CONF.format(music=music, data=f"{work}/data", run=f"{work}/run", logs=f"{work}/logs"))
    p = subprocess.Popen(["mpd", "--no-daemon", conf], env=proc_env(), stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    m = Mpd(f"{work}/run/mpd.sock")
    try:
        m.connect(wait=20)
        m.cmd("update")
        m.wait_updated()
        yield m
    finally:
        m.close()
        p.terminate()
        p.wait(10)
        shutil.rmtree(work, ignore_errors=True)


def elapsed_at_change(m, a, b, skip):
    m.cmd("stop")
    m.cmd("clear")
    m.cmd(f'add "{quote(a)}"')
    m.cmd(f'add "{quote(b)}"')
    m.cmd(f"crossfade {XFADE_S}")
    if skip is not None:
        m.cmd(f"crossfade_skip_album {int(skip)}")
    m.cmd("play 0")
    m.wait(lambda s: s.get("song") == "0" and float(s.get("elapsed", 0)) > 0, what="the first song")
    m.cmd(f"seekcur {SEEK_S}")
    s = m.wait(lambda s: s.get("song") == "1" and float(s.get("elapsed", 0)) > 0, timeout=15, what="the second song")
    return float(s["elapsed"])


patched = pytest.mark.patched_mpd


@pytest.mark.parametrize("a, b, skip, fades", [
    pytest.param("Xfade/1-01.flac", "Xfade/1-02.flac", None, True, id="default-fades-album-tracks"),
    pytest.param("Xfade/1-01.flac", "Xfade/1-02.flac", True, False, id="next-track", marks=patched),
    pytest.param("Xfade/1-03.flac", "Xfade/2-01.flac", True, False, id="next-disc", marks=patched),
    pytest.param("Xfade/1-01.flac", "Xfade/1-03.flac", True, True, id="track-skipped", marks=patched),
    pytest.param("Xfade/1-02.flac", "Other/03.flac", True, True, id="other-album", marks=patched),
    pytest.param("Xfade/1-01.flac", "Z/1-02.flac", True, True, id="other-album-artist", marks=patched),
    pytest.param("Xfade/1-01.flac", "Xfade/1-02.flac", False, True, id="skip-off", marks=patched),
])
def test_crossfade_skips_next_album_track(mpd, a, b, skip, fades):
    elapsed = elapsed_at_change(mpd, a, b, skip)
    if fades:
        assert elapsed > XFADE_S - 0.5, f"{b} started at {elapsed} s: no crossfade"
    else:
        assert elapsed < 1.0, f"{b} started at {elapsed} s: crossfaded"
