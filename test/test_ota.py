import hashlib
import http.server
import os
import threading
import time

import pytest

from harness.util import until

NIGHTLY = "discfw 2026-12-07T21:14:03Z 583c056\nbuildroot 2026.02.3\nversion 1.0.2\n"
STABLE = "discfw 2026-12-07T21:14:03Z 583c056 1.0.1\nbuildroot 2026.02.3\nversion 1.0.1\n"
IMAGE = b"hsqs" + hashlib.sha256(b"discfw").digest() * (3 * 1024 * 1024 // 32)
LOW_BATTERY = "Charge above 40 % or connect USB"
NOTES = "## [1.0.2] - 10.12.2026\n\n### Added\n\n- Shiny `thing`\n"
NOTES_PATH = "/raw/def5678/CHANGELOG.md"


class Server:
    def __init__(self):
        self.files = {}
        self.log = []
        self.slow = False
        server = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                server.log.append(self.path)
                body = server.files.get(self.path)
                if body is None:
                    self.send_error(404)
                    return
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                step = 32768 if server.slow else len(body)
                try:
                    for i in range(0, len(body), step):
                        self.wfile.write(body[i:i + step])
                        if server.slow:
                            time.sleep(0.1)
                except (BrokenPipeError, ConnectionResetError):
                    pass

            def log_message(self, *args):
                pass

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self.httpd.server_port}"
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def publish(self, channel, built="2026-12-10T10:00:00Z", commit="def5678", version="1.0.2", image=IMAGE, sha=None, notes=None):
        base = "/latest/download" if channel == "stable" else "/download/nightly"
        name = f"discfw-{version or built[:10].replace('-', '') + '-' + commit}.squashfs"
        self.files[f"{base}/{name}"] = image
        sha = sha or hashlib.sha256(image).hexdigest()
        self.files[f"{base}/ota.txt"] = (f"name={name} sha256={sha} size={len(image)} built={built} commit={commit} "
                                         f"version={version}\n").encode()
        if notes is not None:
            self.files[f"/raw/{commit}/CHANGELOG.md"] = notes.encode()
        return sha

    def close(self):
        self.httpd.shutdown()
        self.httpd.server_close()


@pytest.fixture
def server():
    s = Server()
    yield s
    s.close()


@pytest.fixture
def ota_stack(make_stack, tmp_path, server):
    def make(release=NIGHTLY, link=True, files=None, **kw):
        rel = tmp_path / "discfw-release"
        rel.write_text(release)
        f = {"run/ota.url": server.url + "\n", **(files or {})}
        if link:
            f["run/dhcp.wlan0.ssid"] = "TestNet\n"
        return make_stack(env={"DISC_RELEASE": str(rel)}, files=f, **kw)
    return make


def ota(dsys):
    return dsys.state()


def wait_ota(dsys, *states, timeout=15.0):
    return until(lambda: (lambda s: s if s["ota"] in states else None)(dsys.state()), f"ota state in {states}", timeout)


def boot(stack, name):
    return os.path.join(stack.data, "boot", name)


def fake_bat(dsys, cap, state="battery", vbus="none"):
    dsys.c.request_line(f"bat fake cap={cap} mv=3800 ma=-30 temp=300 state={state} vbus={vbus} stage=none")
    until(lambda: dsys.state()["cap"] == str(cap), "battery level")


def row(ui, label):
    for r in ui.rows().items:
        if r.text == label:
            return r
    raise KeyError(f"no row {label!r} in {ui.rows().texts()}")


WARNING = "Don't turn off the player"


def overlay(ui):
    texts = ui.texts("top")
    return texts if WARNING in texts else None


def percent(ui):
    for t in overlay(ui) or []:
        if t.endswith(" %"):
            return int(t[:-2])
    return None


def put(stack, name, text):
    path = os.path.join(stack.run, name)
    with open(path + ".new", "w") as f:
        f.write(text)
    os.replace(path + ".new", path)


def open_update(ui):
    ui.page("about")
    ui.tap_row("Version")
    ui.wait(lambda s: s["page"] == "update", what="the Update page")


@pytest.mark.parametrize("channel, installed, offer, want", [
    ("stable", STABLE, {"version": "1.0.2"}, "available"),
    ("stable", STABLE, {"version": "1.0.1"}, "current"),
    ("stable", STABLE, {"version": "1.0.0"}, "current"),
    ("stable", NIGHTLY, {"version": "1.0.2"}, "available"),
    ("stable", NIGHTLY, {"version": "1.0.1"}, "current"),
    ("nightly", NIGHTLY, {"version": "", "built": "2026-12-09T08:47:32Z", "commit": "abc1234"}, "available"),
    ("nightly", NIGHTLY, {"version": "", "built": "2026-12-07T21:14:04Z", "commit": "abc1234"}, "available"),
    ("nightly", NIGHTLY, {"version": "", "built": "2026-12-09T08:47:32Z", "commit": "583c056"}, "current"),
    ("nightly", NIGHTLY, {"version": "", "built": "2026-12-06T08:47:32Z", "commit": "abc1234"}, "current"),
    ("nightly", STABLE, {"version": "", "built": "2026-12-09T08:47:32Z", "commit": "abc1234"}, "available"),
])
def test_check_decides_newer(ota_stack, server, channel, installed, offer, want):
    server.publish(channel, **offer)
    dsys = ota_stack(release=installed, discui=False, settings={"ota.channel": channel}).sys
    dsys.cmd("ota", "check")
    assert wait_ota(dsys, "current", "available")["ota"] == want


def test_pages_make_no_request(ota_stack, server):
    server.publish("stable")
    ui = ota_stack().ui
    open_update(ui)
    assert ui.rows().texts() == ["Installed", "Changelog", "Channel", "Check for updates"]
    assert row(ui, "Installed").sub == "2026-12-07 21:14 UTC · 583c056"
    ui.back()
    ui.back()
    time.sleep(0.5)
    assert server.log == []


def test_check_offers_install_and_marks_version_row(ota_stack, server):
    server.publish("stable")
    stack = ota_stack()
    ui = stack.ui
    open_update(ui)
    ui.tap_row("Check for updates")
    st = ui.wait_modal("confirm")
    assert st["modalt"] == "Install 1.0.2 · def5678? The player restarts."
    ui.tapt("Cancel")
    assert ui.state()["modal"] == 0
    assert row(ui, "Install 1.0.2 · def5678").sub == "3 MB"
    assert "What's new" not in ui.rows().texts()
    assert stack.sys.state()["otanotes"] == "0"
    ui.back()
    version = row(ui, "Version")
    assert (version.sub, version.active) == ("Update available: 1.0.2 · def5678", True)
    assert server.log == ["/latest/download/ota.txt", NOTES_PATH]


def open_notes(ui, tap):
    tap()
    ui.wait(lambda s: s["nav"].endswith(">changelog"), what="the offered changelog")
    texts = ui.texts()
    assert texts[texts.index("What's new"):][:5] == ["What's new", "[1.0.2] - 10.12.2026", "Added", "•", "Shiny thing"]


def test_whats_new_before_install(ota_stack, server):
    server.publish("stable", notes=NOTES)
    stack = ota_stack()
    ui = stack.ui
    open_update(ui)
    ui.tap_row("Check for updates")
    st = ui.wait_modal("confirm")
    assert st["modalt"] == "Install 1.0.2 · def5678? The player restarts."
    assert {"Cancel", "Install", "What's new"} <= set(ui.texts("top"))
    assert stack.sys.state()["otanotes"] == "1"
    with open(os.path.join(stack.run, "ota.changelog.md")) as f:
        assert f.read() == NOTES
    ui.shot("install dialog")
    open_notes(ui, lambda: ui.tapt("What's new"))
    ui.shot("whats new")
    ui.back()
    assert ui.state()["page"] == "update"
    assert ui.rows().texts() == ["Installed", "Changelog", "Channel", "Install 1.0.2 · def5678", "What's new"]
    ui.shot("update page")
    open_notes(ui, lambda: ui.tap_row("What's new"))
    ui.back()
    ui.tap_row("Install 1.0.2 · def5678")
    ui.wait_modal("confirm")
    ui.tapt("Cancel")
    assert (ui.state()["modal"], ui.state()["nav"].endswith(">changelog")) == (0, False)
    ui.tap_row("Install 1.0.2 · def5678")
    ui.wait_modal("confirm")
    ui.tapt("Install")
    wait_ota(stack.sys, "ready", timeout=30)
    assert server.log == ["/latest/download/ota.txt", NOTES_PATH, "/latest/download/ota.txt", "/latest/download/discfw-1.0.2.squashfs"]


@pytest.mark.parametrize("channel, offer, question", [
    ("stable", {}, "Install 1.0.2 · def5678?\nThe player restarts."),
    ("nightly", {"version": "", "built": "2026-12-11T17:37:03Z", "commit": "0ac1d3a"},
     "Install 2026-12-11\n17:37 UTC · 0ac1d3a?\nThe player restarts."),
])
def test_install_question_breaks_only_at_spaces(ota_stack, server, channel, offer, question):
    server.publish(channel, **offer)
    ui = ota_stack(settings={"ota.channel": channel}).ui
    open_update(ui)
    ui.tap_row("Check for updates")
    ui.wait_modal("confirm")
    assert question in ui.texts("top")
    ui.shot(f"question {channel}")


@pytest.mark.parametrize("commit, want", [("583c056", "current"), ("abc1234-dirty", "available")])
def test_no_changelog_request_for_installed_or_local_build(ota_stack, server, commit, want):
    server.publish("nightly", version="", built="2026-12-09T08:47:32Z", commit=commit, notes=NOTES)
    dsys = ota_stack(discui=False, settings={"ota.channel": "nightly"}).sys
    dsys.cmd("ota", "check")
    st = wait_ota(dsys, "current", "available")
    assert (st["ota"], st["otanotes"]) == (want, "0")
    assert server.log == ["/download/nightly/ota.txt"]


def test_changelog_follows_the_last_check(ota_stack, server):
    server.publish("stable", notes=NOTES)
    stack = ota_stack(discui=False)
    dsys, path = stack.sys, os.path.join(stack.run, "ota.changelog.md")
    dsys.cmd("ota", "check")
    assert wait_ota(dsys, "available")["otanotes"] == "1"
    dsys.set("ota.channel", "nightly")
    assert wait_ota(dsys, "idle")["otanotes"] == "0"
    dsys.set("ota.channel", "stable")
    server.publish("stable", commit="fed4321")
    dsys.cmd("ota", "check")
    st = wait_ota(dsys, "available")
    assert (st["otalabel"], st["otanotes"]) == ("1.0.2 · fed4321", "0")
    assert not os.path.exists(path)


def test_oversized_changelog_is_dropped(ota_stack, server):
    server.publish("stable", notes="x" * 300000)
    stack = ota_stack(discui=False)
    stack.sys.cmd("ota", "check")
    assert wait_ota(stack.sys, "available")["otanotes"] == "0"
    assert not [f for f in os.listdir(stack.run) if f.startswith("ota.changelog")]


@pytest.mark.parametrize("publish, status", [(True, "Up to date"), (False, "Not available yet; try again later")])
def test_check_reports_nothing_new(ota_stack, server, publish, status):
    if publish:
        server.publish("stable", version="1.0.1")
    ui = ota_stack(release=STABLE).ui
    open_update(ui)
    ui.tap_row("Check for updates")
    until(lambda: status in ui.rows().texts(), status)
    assert ui.state()["modal"] == 0
    assert "Check for updates" in ui.rows().texts()


def test_check_without_wifi_sends_nothing(ota_stack, server):
    ui = ota_stack(link=False).ui
    open_update(ui)
    ui.tap_row("Check for updates")
    until(lambda: "No Wi-Fi connection" in ui.rows().texts(), "the no-link status")
    assert server.log == []


def test_channel_change_clears_result(ota_stack, server):
    server.publish("stable")
    stack = ota_stack(discui=False)
    stack.sys.cmd("ota", "check")
    wait_ota(stack.sys, "available")
    stack.sys.set("ota.channel", "nightly")
    st = wait_ota(stack.sys, "idle")
    assert st["otalabel"] == ""
    time.sleep(0.3)
    assert server.log == ["/latest/download/ota.txt", NOTES_PATH]


def test_install_arms_trial_boot(ota_stack, server):
    sha = server.publish("stable")
    stack = ota_stack()
    ui = stack.ui
    open_update(ui)
    mark = stack.watch.mark()
    ui.tap_row("Check for updates")
    ui.wait_modal("confirm")
    ui.tapt("Install")
    wait_ota(stack.sys, "ready", timeout=30)
    states = [kv["ota"] for _, _, kv in stack.watch.since(mark, "ota")]
    assert states[:2] == ["checking", "available"] and states[-2:] == ["verifying", "ready"]
    assert "downloading" in states
    with open(boot(stack, "ota")) as f:
        assert f.read() == f"sha256 {sha}\nrelease discfw 2026-12-10T10:00:00Z def5678 1.0.2\ntries 0\n"
    with open(boot(stack, "rootfs.sqfs"), "rb") as f:
        assert f.read() == IMAGE
    assert os.path.exists(boot(stack, "try"))
    assert not os.path.exists(boot(stack, "ota.part")) and not os.path.exists(boot(stack, "ota.new"))
    until(lambda: "Restarting to install…" in ui.rows().texts(), "the restarting row")
    assert server.log == ["/latest/download/ota.txt", NOTES_PATH, "/latest/download/ota.txt", "/latest/download/discfw-1.0.2.squashfs"]


@pytest.mark.parametrize("cap, state, vbus, allowed", [(40, "battery", "none", False), (41, "battery", "none", True),
                                                       (10, "charging", "usb", True)])
def test_install_battery_rule(ota_stack, server, cap, state, vbus, allowed):
    server.publish("stable")
    dsys = ota_stack(discui=False).sys
    fake_bat(dsys, cap, state, vbus)
    dsys.cmd("ota", "check")
    wait_ota(dsys, "available")
    r = dsys.raw("ota", "install")
    if allowed:
        assert r.ok
        wait_ota(dsys, "ready", timeout=30)
    else:
        assert not r.ok and r.kv["msg"] == LOW_BATTERY
        assert ota(dsys)["ota"] == "available"


def test_low_battery_install_row_toasts(ota_stack, server):
    server.publish("stable")
    stack = ota_stack()
    ui = stack.ui
    fake_bat(stack.sys, 30)
    open_update(ui)
    ui.tap_row("Check for updates")
    ui.wait(lambda s: s["toast"] == LOW_BATTERY, what="the battery toast")
    assert ui.state()["modal"] == 0
    until(lambda: LOW_BATTERY in ui.rows().texts(), "the battery status row")
    ui.tap_row("Install 1.0.2 · def5678")
    assert ui.state()["modal"] == 0
    assert ota(stack.sys)["ota"] == "available"


def test_install_refused_outside_player_mode(ota_stack, server):
    server.publish("stable")
    dsys = ota_stack(discui=False, mode="rtp", wifi=True).sys
    dsys.cmd("ota", "check")
    wait_ota(dsys, "available")
    r = dsys.raw("ota", "install")
    assert not r.ok and r.kv["msg"] == "Updates install in Player mode"


def test_damaged_download_leaves_nothing(ota_stack, server):
    server.publish("stable", sha="0" * 64)
    stack = ota_stack()
    ui = stack.ui
    open_update(ui)
    ui.tap_row("Check for updates")
    ui.wait_modal("confirm")
    ui.tapt("Install")
    until(lambda: "Download damaged; try again" in ui.rows().texts(), "the damaged status", 30)
    assert os.listdir(os.path.join(stack.data, "boot")) == [".lock"]


def test_release_changed_after_check(ota_stack, server):
    server.publish("stable")
    dsys = ota_stack(discui=False).sys
    dsys.cmd("ota", "check")
    wait_ota(dsys, "available")
    server.publish("stable", image=IMAGE + b"x")
    dsys.cmd("ota", "install")
    assert wait_ota(dsys, "error")["otaerr"] == "changed"


def test_stop_download(ota_stack, server):
    server.publish("stable")
    server.slow = True
    stack = ota_stack()
    ui = stack.ui
    open_update(ui)
    ui.tap_row("Check for updates")
    ui.wait_modal("confirm")
    ui.tapt("Install")
    r = until(lambda: next((r for r in ui.rows().items if r.text.startswith("Downloading… ")), None), "the download row")
    ui.row(r.i)
    assert ui.wait_modal("confirm")["modalt"] == "Stop the download?"
    ui.tapt("Stop")
    wait_ota(stack.sys, "available")
    until(lambda: not os.path.exists(boot(stack, "ota.part")), "the partial download removed")
    assert not os.path.exists(boot(stack, "try"))
    until(lambda: "Install 1.0.2 · def5678" in ui.rows().texts(), "the install row back")


def test_off_in_build_without_ota(make_stack):
    stack = make_stack(ota=False)
    ui = stack.ui
    ui.page("about")
    version = row(ui, "Version")
    assert not version.active
    ui.row(version.i)
    ui.wait(lambda s: s["nav"].endswith(">changelog"), what="the changelog")
    r = stack.sys.raw("ota", "check")
    assert not r.ok and r.kv["msg"] == "updates are off in this build"
    assert stack.sys.state()["ota"] == "off"


@pytest.mark.parametrize("kind, toast", [
    ("ok", "Updated to 1.0.2 · def5678"),
    ("start", "Update failed: the new version didn't start"),
    ("battery", "Update stopped: battery low"),
    ("write", "Update failed: couldn't write it; use the flasher app"),
])
def test_result_toast_after_restart(ota_stack, kind, toast):
    stack = ota_stack(files={"data/ota.result": f"{kind} discfw 2026-12-10T10:00:00Z def5678 1.0.2\n"})
    stack.ui.wait(lambda s: s["toast"] == toast, what=f"toast {toast!r}")
    assert not os.path.exists(os.path.join(stack.data, "ota.result"))
    assert stack.sys.state()["ota"] == ("error" if kind == "write" else "idle")


def test_installing_shows_each_step(ota_stack):
    stack = ota_stack(files={"run/ota.installing": "start blocks=40\n"})
    ui, dsys = stack.ui, stack.sys
    ui.wait(lambda s: overlay(ui), what="the installing overlay")
    assert "Installing update" in overlay(ui) and not any(t.endswith(" %") for t in overlay(ui))
    st = dsys.state()
    assert (st["otaphase"], st["otablocks"], st["otamap"]) == ("start", "40", "")
    ui.shot("start")

    for profile in ("performance", "balanced", "saver"):
        dsys.set(f"power.{profile}.dim_s", "1")
    put(stack, "ota.installing", "test blocks=40 secs=4\n")
    ui.wait(lambda s: "Trying the new version" in (overlay(ui) or []), what="the test step")
    assert 0 < int(dsys.state()["otaleft"]) <= 4000
    ui.wait(lambda s: 35 <= (percent(ui) or 0) < 70, what="the test half done", timeout=6)
    ui.shot("test")
    mark = stack.watch.mark()
    time.sleep(2.5)
    assert dsys.state()["screen"] == "on"
    assert percent(ui) == 70

    put(stack, "ota.installing", "write blocks=40\n")
    ui.wait(lambda s: "70 %" in (overlay(ui) or []), what="the write step before the first block")
    put(stack, "ota.blocks", "write 20 " + "uuwwu" * 4 + "." * 20 + "\n")
    ui.wait(lambda s: "82 %" in (overlay(ui) or []), what="half the blocks written")
    st = dsys.state()
    assert (st["otaphase"], st["otadone"], st["otablocks"]) == ("write", "20", "40")
    assert "Installing update" in overlay(ui)
    ui.shot("write")

    put(stack, "ota.blocks", "check 30 " + "uuwwu" * 8 + "\n")
    ui.wait(lambda s: "Checking the update" in (overlay(ui) or []) and "98 %" in overlay(ui), what="the check step")
    ui.shot("check")

    put(stack, "ota.installing", "restart blocks=40\n")
    ui.wait(lambda s: "Restarting" in (overlay(ui) or []), what="the restart step")
    assert not any(t.endswith(" %") for t in overlay(ui))
    ui.shot("restart")

    os.unlink(os.path.join(stack.run, "ota.installing"))
    dsys.cmd("ota", "result")
    wait_ota(dsys, "idle")
    ui.wait(lambda s: not overlay(ui), what="the overlay closed")
    assert dsys.state()["otaphase"] == ""
    stack.watch.wait("screen", lambda kv: kv["state"] == "dim", since=mark, timeout=8)


def test_installing_blocks_power_off(ota_stack):
    stack = ota_stack(files={"run/ota.installing": ""})
    ui = stack.ui
    ui.wait(lambda s: overlay(ui), what="the installing overlay")
    assert stack.sys.state()["ota"] == "installing"
    stack.sys.cmd("poweroff")
    ui.wait(lambda s: s["toast"] == "Installing update. Don't turn off the player", what="the refusal toast")
    assert stack.procs["discsys"].alive()
    os.unlink(os.path.join(stack.run, "ota.installing"))
    stack.sys.cmd("ota", "result")
    wait_ota(stack.sys, "idle")
    ui.wait(lambda s: not overlay(ui), what="the overlay hidden")
