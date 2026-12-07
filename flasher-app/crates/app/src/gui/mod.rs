mod frame;

use std::borrow::Cow;
use std::collections::VecDeque;
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use discfw_flasher_core::image::{self, Flavor, Image};
use discfw_flasher_core::maskrom::{session, usb};
use discfw_flasher_core::platform::udev;
use discfw_flasher_core::serial::{console, update};
use discfw_flasher_core::release::{self, Channel};
use discfw_flasher_core::{AFTER_FULL_WRITE, Error, Event, Reporter, stock};
use gpui::{
    App, Bounds, ClipboardItem, Context, FontWeight, Hsla, ResizeEdge, SharedString, TitlebarOptions, Window, WindowBounds,
    WindowOptions, div, prelude::*, px, relative, rgb, size,
};

const FONT: &str = "IBM Plex Sans";
const BG: u32 = 0x15171c;
const PANEL: u32 = 0x1e2128;
const PANEL_HOVER: u32 = 0x272b34;
const BORDER: u32 = 0x2e333d;
const TEXT: u32 = 0xe6e8eb;
const MUTED: u32 = 0x9aa1ab;
const ACCENT: u32 = 0x4f8cff;
const DANGER: u32 = 0xff6b6b;
const OK: u32 = 0x46c46e;
const WARN: u32 = 0xe8b04b;

#[derive(Clone, Copy, PartialEq, Eq)]
enum Action {
    Install,
    Update,
    Restore,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Source {
    Latest,
    File,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Screen {
    Home,
    Source,
    Connect,
    Run,
    Done,
}

#[derive(Default)]
struct Shared {
    events: VecDeque<Event>,
    finished: Option<Result<String, (String, bool)>>,
}

struct Flasher {
    screen: Screen,
    action: Action,
    source: Source,
    channel: Channel,
    latest: Option<(Image, String)>,
    file: Option<Image>,
    stock_zip: Option<PathBuf>,
    note: Option<(String, u32)>,
    busy: bool,
    udev: udev::State,
    udev_note: Option<String>,
    maskrom: usize,
    maskrom_speed: String,
    ports: Vec<String>,
    #[cfg(windows)]
    driver: discfw_flasher_core::platform::winusb::DriverState,
    stage: String,
    progress: Option<(u64, u64)>,
    log: Vec<String>,
    started: Instant,
    reporter: Option<Reporter>,
    fetching: Option<Reporter>,
    shared: Arc<Mutex<Shared>>,
    result: Option<Result<String, (String, bool)>>,
    last_poll: Instant,
    edge: Option<ResizeEdge>,
    should_move: bool,
}

impl Flasher {
    fn new(cx: &mut Context<Self>) -> Self {
        cx.spawn(async move |this, cx| {
            loop {
                cx.background_executor().timer(Duration::from_millis(100)).await;
                if this.update(cx, |this, cx| this.tick(cx)).is_err() {
                    break;
                }
            }
        })
        .detach();
        Flasher {
            screen: Screen::Home,
            action: Action::Install,
            source: Source::Latest,
            channel: Channel::Stable,
            latest: None,
            file: None,
            stock_zip: None,
            note: None,
            busy: false,
            udev: udev::state(),
            udev_note: None,
            maskrom: 0,
            maskrom_speed: String::new(),
            ports: Vec::new(),
            #[cfg(windows)]
            driver: discfw_flasher_core::platform::winusb::DriverState::Absent,
            stage: String::new(),
            progress: None,
            log: Vec::new(),
            started: Instant::now(),
            reporter: None,
            fetching: None,
            shared: Arc::default(),
            result: None,
            last_poll: Instant::now() - Duration::from_secs(10),
            edge: None,
            should_move: false,
        }
    }

    fn tick(&mut self, cx: &mut Context<Self>) {
        let mut changed = false;
        {
            let mut sh = self.shared.lock().unwrap();
            while let Some(e) = sh.events.pop_front() {
                changed = true;
                match e {
                    Event::Stage(s) => {
                        self.log.push(format!("— {s}"));
                        self.stage = s;
                        self.progress = None;
                    }
                    Event::Log(s) => self.log.push(s),
                    Event::Progress { done, total } => self.progress = Some((done, total)),
                }
            }
            if let Some(r) = sh.finished.take() {
                self.result = Some(r);
                self.reporter = None;
                self.screen = Screen::Done;
                changed = true;
            }
        }
        if self.log.len() > 2000 {
            self.log.drain(..self.log.len() - 2000);
        }
        if matches!(self.screen, Screen::Home | Screen::Connect) && self.last_poll.elapsed() > Duration::from_millis(700) {
            self.last_poll = Instant::now();
            let devs = usb::devices();
            let speed = devs.first().map(usb::describe).unwrap_or_default();
            let ports: Vec<String> = console::find_ports().into_iter().map(|p| p.name).collect();
            #[cfg(windows)]
            let driver = discfw_flasher_core::platform::winusb::driver_state();
            #[cfg(windows)]
            if driver != self.driver {
                self.driver = driver;
                changed = true;
            }
            if devs.len() != self.maskrom || ports != self.ports || speed != self.maskrom_speed {
                self.maskrom = devs.len();
                self.maskrom_speed = speed;
                self.ports = ports;
                changed = true;
            }
        }
        if changed || self.screen == Screen::Run {
            cx.notify();
        }
    }

    fn go(&mut self, screen: Screen, cx: &mut Context<Self>) {
        self.screen = screen;
        self.note = None;
        cx.notify();
    }

    fn choose(&mut self, action: Action, cx: &mut Context<Self>) {
        self.action = action;
        self.source = Source::Latest;
        self.latest = None;
        self.file = None;
        self.stock_zip = None;
        self.go(Screen::Source, cx);
    }

    fn set_source(&mut self, source: Source, cx: &mut Context<Self>) {
        if !self.busy && source != self.source {
            self.source = source;
            self.note = None;
            cx.notify();
        }
    }

    fn set_channel(&mut self, channel: Channel, cx: &mut Context<Self>) {
        if !self.busy && channel != self.channel {
            self.channel = channel;
            self.latest = None;
            self.note = None;
            cx.notify();
        }
    }

    fn image(&self) -> Option<&Image> {
        match self.source {
            Source::Latest => self.latest.as_ref().map(|(img, _)| img),
            Source::File => self.file.as_ref(),
        }
    }

    fn check(&mut self, img: Result<Image, Error>) -> Option<Image> {
        let refusal = match &img {
            Ok(i) if self.action == Action::Update && !i.has_discflash => {
                Some("This image has no /usr/sbin/discflash, so it cannot update over USB serial; use Install.".into())
            }
            Ok(i) if self.action == Action::Update && i.flavor == Flavor::Stock => Some("The stock firmware goes back with Restore stock, not Update.".into()),
            Ok(_) => None,
            Err(e) => Some(e.to_string()),
        };
        self.note = refusal.map(|n| (n, DANGER));
        img.ok().filter(|_| self.note.is_none())
    }

    fn pick_file(&mut self, zip: bool, cx: &mut Context<Self>) {
        let dialog = if zip {
            rfd::AsyncFileDialog::new().set_title("Choose FiiO's V2.57 update").add_filter("FiiO update (zip)", &["zip"])
        } else {
            rfd::AsyncFileDialog::new().set_title("Choose a discfw image").add_filter("discfw image (*.squashfs)", &["squashfs"])
        };
        cx.spawn(async move |this, cx| {
            let Some(file) = dialog.pick_file().await else { return };
            let path = file.path().to_path_buf();
            let _ = this.update(cx, |this, cx| {
                if zip {
                    this.stock_zip = Some(path);
                } else {
                    this.busy = true;
                    cx.spawn(async move |this, cx| {
                        let img = cx.background_executor().spawn(async move { image::open(&path) }).await;
                        let _ = this.update(cx, |this, cx| {
                            this.busy = false;
                            this.file = this.check(img);
                            cx.notify();
                        });
                    })
                    .detach();
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn download_latest(&mut self, cx: &mut Context<Self>) {
        let shared = self.shared.clone();
        *shared.lock().unwrap() = Shared::default();
        let rep = Reporter::new(move |e| shared.lock().unwrap().events.push_back(e));
        self.fetching = Some(rep.clone());
        self.busy = true;
        self.latest = None;
        self.note = None;
        let channel = self.channel;
        self.stage = format!("Looking up the newest {} discfw image", channel.name());
        self.progress = None;
        cx.notify();
        cx.spawn(async move |this, cx| {
            let r = cx
                .background_executor()
                .spawn(async move {
                    let rel = release::latest(channel)?;
                    let path = release::download(&rel, &rep)?;
                    Ok::<_, Error>((rel, image::open(&path)?))
                })
                .await;
            let _ = this.update(cx, |this, cx| {
                this.busy = false;
                this.fetching = None;
                match r {
                    Ok((rel, img)) => this.latest = this.check(Ok(img)).map(|img| (img, rel.name)),
                    Err(Error::Cancelled) => this.note = Some(("Download cancelled".into(), MUTED)),
                    Err(e) => this.note = Some((e.to_string(), DANGER)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn install_udev(&mut self, cx: &mut Context<Self>) {
        self.udev_note = Some("Asking for the administrator password…".into());
        cx.notify();
        cx.spawn(async move |this, cx| {
            let r = cx.background_executor().spawn(async move { udev::install_with_pkexec() }).await;
            let _ = this.update(cx, |this, cx| {
                this.udev = udev::state();
                this.udev_note = match r {
                    Ok(()) => Some("USB access rule installed. Unplug and replug the Disc.".into()),
                    Err(e) => Some(format!("Could not install the rule ({e}). Copy the command and run it in a terminal.")),
                };
                cx.notify();
            });
        })
        .detach();
    }

    #[cfg(windows)]
    fn bind_driver(&mut self, cx: &mut Context<Self>) {
        self.note = Some(("Waiting for the administrator prompt…".into(), MUTED));
        cx.notify();
        cx.spawn(async move |this, cx| {
            let r = cx.background_executor().spawn(async move { discfw_flasher_core::platform::winusb::elevate_and_bind() }).await;
            let _ = this.update(cx, |this, cx| {
                this.note = Some(match r {
                    Ok(()) => ("WinUSB driver installed.".into(), OK),
                    Err(e) => (e.to_string(), DANGER),
                });
                this.last_poll = Instant::now() - Duration::from_secs(10);
                cx.notify();
            });
        })
        .detach();
    }

    fn start(&mut self, cx: &mut Context<Self>) {
        let shared = self.shared.clone();
        *shared.lock().unwrap() = Shared::default();
        let sink = shared.clone();
        let rep = Reporter::new(move |e| sink.lock().unwrap().events.push_back(e));
        self.reporter = Some(rep.clone());
        self.log.clear();
        self.stage = "Starting".into();
        self.progress = None;
        self.result = None;
        self.started = Instant::now();
        self.screen = Screen::Run;
        let action = self.action;
        let image = self.image().cloned();
        let zip = if self.source == Source::File { self.stock_zip.clone() } else { None };
        std::thread::spawn(move || {
            let r = run_job(action, image, zip, &rep);
            let done = match r {
                Ok(s) => Ok(s),
                Err(e) => {
                    let written = matches!(e, Error::Device { written: true, .. });
                    Err((e.to_string(), written))
                }
            };
            shared.lock().unwrap().finished = Some(done);
        });
        cx.notify();
    }
}

fn run_job(action: Action, image: Option<Image>, zip: Option<PathBuf>, rep: &Reporter) -> Result<String, Error> {
    match action {
        Action::Install => {
            let img = image.ok_or_else(|| Error::Image("no image".into()))?;
            let out = session::run(session::Job::Write { image: &img, skip_same: true }, rep)?;
            Ok(format!("{}\n\n{AFTER_FULL_WRITE}", out.summary))
        }
        Action::Restore => {
            let path = stock::image(zip.as_deref(), rep)?;
            let img = image::open(&path)?;
            let out = session::run(session::Job::Write { image: &img, skip_same: true }, rep)?;
            Ok(format!("{}\n\n{AFTER_FULL_WRITE}", out.summary))
        }
        Action::Update => {
            let img = image.ok_or_else(|| Error::Image("no image".into()))?;
            let s = update::update(&img, None, rep)?;
            Ok(format!("{s}\n\nThe player now runs the new version and starts it from the NAND from now on."))
        }
    }
}

fn window_title() -> String {
    format!("discfw flasher {}", crate::VERSION)
}

fn c(v: u32) -> Hsla {
    rgb(v).into()
}

fn title(t: impl Into<SharedString>) -> impl IntoElement {
    div().text_xl().font_weight(FontWeight::SEMIBOLD).text_color(c(TEXT)).child(t.into())
}

fn muted(t: impl Into<SharedString>) -> impl IntoElement {
    div().text_sm().text_color(c(MUTED)).child(t.into())
}

fn colored(t: impl Into<SharedString>, color: u32) -> impl IntoElement {
    div().text_sm().text_color(c(color)).child(t.into())
}

fn button(id: &'static str, label: impl Into<SharedString>, primary: bool, enabled: bool) -> gpui::Stateful<gpui::Div> {
    let (bg, fg) = match (primary, enabled) {
        (_, false) => (PANEL, MUTED),
        (true, true) => (ACCENT, 0xffffff),
        (false, true) => (PANEL_HOVER, TEXT),
    };
    let b = div()
        .id(id)
        .px_4()
        .py_2()
        .rounded_md()
        .bg(c(bg))
        .text_color(c(fg))
        .text_sm()
        .font_weight(FontWeight::SEMIBOLD)
        .child(label.into());
    if enabled { b.cursor_pointer().hover(|s| s.opacity(0.85)) } else { b }
}

fn card(id: &'static str, heading: &'static str, text: &'static str) -> gpui::Stateful<gpui::Div> {
    div()
        .id(id)
        .flex()
        .flex_col()
        .gap_1()
        .p_4()
        .rounded_lg()
        .bg(c(PANEL))
        .border_1()
        .border_color(c(BORDER))
        .cursor_pointer()
        .hover(|s| s.bg(c(PANEL_HOVER)).border_color(c(ACCENT)))
        .child(div().text_base().font_weight(FontWeight::SEMIBOLD).text_color(c(TEXT)).child(heading))
        .child(muted(text))
}

fn radio(id: &'static str, label: &'static str, selected: bool, enabled: bool) -> gpui::Stateful<gpui::Div> {
    let r = div()
        .id(id)
        .flex()
        .items_center()
        .gap_2()
        .text_sm()
        .text_color(c(if enabled { TEXT } else { MUTED }))
        .child(
            div()
                .size(px(16.))
                .flex_none()
                .flex()
                .items_center()
                .justify_center()
                .rounded_full()
                .border_2()
                .border_color(c(if selected { ACCENT } else { MUTED }))
                .when(selected, |d| d.child(div().size(px(8.)).rounded_full().bg(c(ACCENT)))),
        )
        .child(label);
    if enabled { r.cursor_pointer() } else { r }
}

fn option_body() -> gpui::Div {
    div().flex().flex_col().gap_2().pl(px(24.))
}

fn image_card(img: &Image, release: Option<&str>) -> impl IntoElement {
    div()
        .flex()
        .flex_col()
        .gap_1()
        .p_3()
        .rounded_md()
        .bg(c(PANEL))
        .child(div().text_sm().text_color(c(TEXT)).child(img.describe()))
        .when_some(release, |d, r| d.child(muted(r.to_string())))
        .child(muted(img.path.display().to_string()))
        .child(muted(format!("sha256 {}", img.sha256)))
}

fn progress_bar(p: Option<(u64, u64)>) -> impl IntoElement {
    let frac = match p {
        Some((d, t)) if t > 0 => (d as f32 / t as f32).clamp(0.0, 1.0),
        _ => 0.0,
    };
    div().h(px(8.)).w_full().rounded_full().bg(c(PANEL)).child(div().h_full().rounded_full().bg(c(ACCENT)).w(relative(frac)))
}

fn percent(p: Option<(u64, u64)>) -> Option<u64> {
    p.and_then(|(d, t)| (d * 100).checked_div(t))
}

fn steps(lines: &[&str]) -> impl IntoElement {
    div().flex().flex_col().gap_1().children(
        lines.iter().enumerate().map(|(i, l)| {
            div()
                .flex()
                .gap_2()
                .text_sm()
                .text_color(c(TEXT))
                .child(div().text_color(c(ACCENT)).font_weight(FontWeight::SEMIBOLD).child(format!("{}.", i + 1)))
                .child(l.to_string())
        }),
    )
}

impl Flasher {
    fn udev_banner(&self, cx: &mut Context<Self>) -> Option<impl IntoElement> {
        if !matches!(self.udev, udev::State::Missing | udev::State::MaskRomOnly) {
            return None;
        }
        let msg = if self.udev == udev::State::Missing {
            "Linux needs a udev rule before this program may talk to the Disc without root."
        } else {
            "The installed rule covers mask-ROM only; Update also needs access to discfw's serial console."
        };
        Some(
            div()
                .flex()
                .flex_col()
                .gap_2()
                .p_3()
                .rounded_md()
                .border_1()
                .border_color(c(WARN))
                .child(colored(msg, WARN))
                .when_some(self.udev_note.clone(), |d, n| d.child(muted(n)))
                .child(
                    div()
                        .flex()
                        .gap_2()
                        .when(udev::has_pkexec(), |d| {
                            d.child(button("udev-install", "Install USB access rule", true, true).on_click(cx.listener(|this, _, _, cx| this.install_udev(cx))))
                        })
                        .child(button("udev-copy", "Copy terminal command", false, true).on_click(cx.listener(|this, _, _, cx| {
                            cx.write_to_clipboard(ClipboardItem::new_string(udev::install_command()));
                            this.udev_note = Some("Command copied. Paste it into a terminal.".into());
                            cx.notify();
                        }))),
                ),
        )
    }

    fn home(&mut self, cx: &mut Context<Self>) -> gpui::Div {
        div()
            .flex()
            .flex_col()
            .gap_4()
            .children(self.udev_banner(cx))
            .child(card("a-install", "Install", "Full write over USB in mask-ROM mode").on_click(cx.listener(|this, _, _, cx| this.choose(Action::Install, cx))))
            .child(card("a-update", "Update", "The player already runs discfw: update it over USB").on_click(cx.listener(|this, _, _, cx| this.choose(Action::Update, cx))))
            .child(card("a-restore", "Restore stock firmware", "Put stock system back").on_click(cx.listener(|this, _, _, cx| this.choose(Action::Restore, cx))))
            .child(
                div()
                    .id("github")
                    .text_xs()
                    .text_color(c(MUTED))
                    .cursor_pointer()
                    .hover(|s| s.text_color(c(ACCENT)))
                    .child(format!("Custom firmware for Snowsky Disc: github.com/{}", release::REPO))
                    .on_click(|_, _, cx| cx.open_url(&format!("https://github.com/{}", release::REPO))),
            )
    }

    fn source_radios(&self, labels: [&'static str; 2], cx: &mut Context<Self>) -> [gpui::Stateful<gpui::Div>; 2] {
        let enabled = !self.busy;
        [(Source::Latest, "src-latest", labels[0]), (Source::File, "src-file", labels[1])].map(|(src, id, label)| {
            radio(id, label, self.source == src, enabled).on_click(cx.listener(move |this, _, _, cx| this.set_source(src, cx)))
        })
    }

    fn channel_switch(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let enabled = !self.busy;
        div().flex().rounded_md().border_1().border_color(c(BORDER)).children([(Channel::Stable, "ch-stable", "Stable"), (Channel::Nightly, "ch-nightly", "Nightly")].map(
            |(ch, id, label)| {
                let selected = self.channel == ch;
                let s = div()
                    .id(id)
                    .px_3()
                    .py_2()
                    .rounded_md()
                    .text_sm()
                    .font_weight(FontWeight::SEMIBOLD)
                    .when(selected, |d| d.bg(c(PANEL_HOVER)))
                    .text_color(c(if selected && enabled { TEXT } else { MUTED }))
                    .child(label);
                if enabled { s.cursor_pointer().on_click(cx.listener(move |this, _, _, cx| this.set_channel(ch, cx))) } else { s }
            },
        ))
    }

    fn note_view(&self) -> Option<impl IntoElement> {
        self.note.as_ref().map(|(n, col)| colored(n.clone(), *col))
    }

    fn choose_file_button(&self, zip: bool, cx: &mut Context<Self>) -> impl IntoElement {
        let enabled = !self.busy;
        div().flex().child(button("file", "Choose file…", false, enabled).on_click(cx.listener(move |this, _, _, cx| {
            if !this.busy {
                this.pick_file(zip, cx)
            }
        })))
    }

    fn source(&mut self, cx: &mut Context<Self>) -> gpui::Div {
        let fetching = self.fetching.is_some();
        let restore = self.action == Action::Restore;
        let heading = match self.action {
            Action::Install => "Install",
            Action::Update => "Update",
            Action::Restore => "Restore stock firmware",
        };
        let labels = if restore {
            ["Download FiiO's V2.57 update from fiio-firmware.fiio.net", "Use a downloaded FiiO update (zip)"]
        } else {
            ["Download the newest image from GitHub", "Use an image file (*.squashfs)"]
        };
        let [latest, file] = self.source_radios(labels, cx);
        let body = match (self.source, restore) {
            (Source::Latest, true) => None,
            (Source::File, true) => Some(
                option_body()
                    .child(self.choose_file_button(true, cx))
                    .when_some(self.stock_zip.as_ref(), |d, p| d.child(muted(p.display().to_string()))),
            ),
            (Source::Latest, false) => {
                let mut b = option_body().child(div().flex().items_center().gap_2().child(self.channel_switch(cx)).child(
                    button("latest", "Download", true, !self.busy).on_click(cx.listener(|this, _, _, cx| {
                        if !this.busy {
                            this.download_latest(cx)
                        }
                    })),
                ));
                if fetching {
                    let pct = percent(self.progress).map(|p| format!("  {p}%")).unwrap_or_default();
                    b = b.child(muted(format!("{}{pct}", self.stage))).child(progress_bar(self.progress)).child(div().flex().child(
                        button("cancel-download", "Cancel", false, true).on_click(cx.listener(|this, _, _, cx| {
                            if let Some(r) = &this.fetching {
                                r.cancel();
                            }
                            cx.notify();
                        })),
                    ));
                }
                Some(b.when_some(self.latest.as_ref(), |d, (img, rel)| d.child(image_card(img, Some(rel)))))
            }
            (Source::File, false) => Some(option_body().child(self.choose_file_button(false, cx)).when_some(self.file.as_ref(), |d, img| d.child(image_card(img, None)))),
        };
        let body = body.map(|b| b.children(self.note_view()));
        let (first, second) = match self.source {
            Source::Latest => (body, None),
            Source::File => (None, body),
        };
        let ready = !self.busy && if restore { self.source == Source::Latest || self.stock_zip.is_some() } else { self.image().is_some() };
        div()
            .flex()
            .flex_col()
            .gap_4()
            .child(title(heading))
            .child(div().flex().flex_col().gap_3().child(latest).children(first).child(file).children(second))
            .child(div().flex().gap_2().child(button("back", "Back", false, !fetching).on_click(cx.listener(move |this, _, _, cx| {
                if !fetching {
                    this.go(Screen::Home, cx)
                }
            }))).child(
                button("next", "Next", true, ready).on_click(cx.listener(move |this, _, _, cx| {
                    if ready {
                        this.go(Screen::Connect, cx)
                    }
                })),
            ))
    }

    fn connect(&mut self, cx: &mut Context<Self>) -> gpui::Div {
        let serial = self.action == Action::Update;
        let mut d = div().flex().flex_col().gap_4();
        let ready;
        if serial {
            d = d.child(title("Connect the player")).child(steps(&[
                "Turn the player on; it must run discfw in player mode.",
                "Connect it to this computer with a USB data cable.",
            ]));
            ready = self.ports.len() == 1;
            d = d.child(match self.ports.len() {
                0 => colored("Waiting for discfw's USB console…", MUTED).into_any_element(),
                1 => colored(format!("Found the player on {}", self.ports[0]), OK).into_any_element(),
                n => colored(format!("{n} players connected; connect only one"), DANGER).into_any_element(),
            });
        } else {
            d = d.child(title("Put the Disc in mask-ROM mode")).child(steps(&[
                "Unplug USB and turn the Disc off (hold Power until it is off).",
                "Hold Volume Down.",
                "While holding it, plug the USB cable into this computer. The screen stays black.",
                "Release Volume Down after about 3 seconds.",
            ]));
            ready = self.maskrom == 1;
            d = d.child(match self.maskrom {
                0 => colored("Waiting for the Disc in mask-ROM mode…", MUTED).into_any_element(),
                1 => colored(format!("Found: {}", self.maskrom_speed), OK).into_any_element(),
                n => colored(format!("{n} devices in mask-ROM mode; connect only one"), DANGER).into_any_element(),
            });
            #[cfg(windows)]
            if self.driver == discfw_flasher_core::platform::winusb::DriverState::NoDriver {
                d = d.child(colored("Windows has no driver for the Disc in mask-ROM mode yet", WARN)).child(
                    div().flex().child(button("driver", "Install WinUSB driver (administrator)", true, true).on_click(cx.listener(|this, _, _, cx| this.bind_driver(cx)))),
                );
            }
            d = d.child(muted("Writes only the rootfs partition. Takes about a few minutes. Keep USB connected"));
        }
        if let Some((n, col)) = &self.note {
            d = d.child(colored(n.clone(), *col));
        }
        let label = match self.action {
            Action::Install => "Install",
            Action::Update => "Update",
            Action::Restore => "Restore stock",
        };
        d.child(div().flex().gap_2().child(button("back", "Back", false, true).on_click(cx.listener(|this, _, _, cx| this.go(Screen::Source, cx)))).child(
            button("start", label, true, ready).on_click(cx.listener(move |this, _, _, cx| {
                if ready {
                    this.start(cx)
                }
            })),
        ))
    }

    fn run_view(&mut self, cx: &mut Context<Self>) -> gpui::Div {
        let elapsed = self.started.elapsed().as_secs();
        let can_cancel = self.reporter.as_ref().is_some_and(|r| r.can_cancel());
        div()
            .flex()
            .flex_col()
            .gap_3()
            .size_full()
            .child(title(self.stage.clone()))
            .child(progress_bar(self.progress))
            .child(muted(format!(
                "{}{}:{:02} elapsed",
                percent(self.progress).map(|p| format!("{p}%  ·  ")).unwrap_or_default(),
                elapsed / 60,
                elapsed % 60
            )))
            .child(self.log_view())
            .child(if can_cancel {
                div().flex().child(button("cancel", "Cancel", false, true).on_click(cx.listener(|this, _, _, cx| {
                    if let Some(r) = &this.reporter {
                        r.cancel();
                    }
                    cx.notify();
                })))
            } else {
                div().child(colored("Writing — do not unplug the Disc.", WARN))
            })
    }

    fn log_view(&self) -> impl IntoElement {
        div()
            .id("log")
            .flex()
            .flex_col()
            .flex_1()
            .min_h(px(120.))
            .p_2()
            .rounded_md()
            .bg(c(PANEL))
            .overflow_y_scroll()
            .text_xs()
            .text_color(c(MUTED))
            .children(self.log.iter().rev().take(400).rev().map(|l| div().child(l.clone())))
    }

    fn done(&mut self, cx: &mut Context<Self>) -> gpui::Div {
        let mut d = div().flex().flex_col().gap_3().size_full();
        match &self.result {
            Some(Ok(s)) => {
                d = d.child(title("Done")).children(s.split("\n\n").map(|p| colored(p.to_string(), TEXT)));
            }
            Some(Err((e, written))) => {
                let advice = if *written {
                    "The rootfs is incomplete. Do not start the player from it: run the same write again (a new mask-ROM session is fine)."
                } else {
                    "Nothing was written; the Disc still has its previous system."
                };
                d = d.child(title("Failed")).child(colored(e.clone(), DANGER)).child(muted(advice));
            }
            None => {}
        }
        d.child(self.log_view()).child(
            div()
                .flex()
                .gap_2()
                .child(button("again", "Back to start", true, true).on_click(cx.listener(|this, _, _, cx| {
                    this.latest = None;
                    this.file = None;
                    this.go(Screen::Home, cx)
                })))
                .child(button("copy-log", "Copy log", false, true).on_click(cx.listener(|this, _, _, cx| {
                    cx.write_to_clipboard(ClipboardItem::new_string(this.log.join("\n")));
                }))),
        )
    }
}

impl Render for Flasher {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let body = match self.screen {
            Screen::Home => self.home(cx),
            Screen::Source => self.source(cx),
            Screen::Connect => self.connect(cx),
            Screen::Run => self.run_view(cx),
            Screen::Done => self.done(cx),
        };
        let scroll = matches!(self.screen, Screen::Home | Screen::Source | Screen::Connect);
        let content = div()
            .id("root")
            .flex_1()
            .min_h(px(0.))
            .p_6()
            .flex()
            .flex_col()
            .when(scroll, |d| d.overflow_y_scroll())
            .child(body.when(!scroll, |b| b.flex_1()));
        self.frame(content, window, cx)
    }
}

struct StderrLog;

impl log::Log for StderrLog {
    fn enabled(&self, m: &log::Metadata) -> bool {
        m.level() <= log::max_level() && (m.level() <= log::Level::Warn || m.target().starts_with("gpui") || m.target().starts_with("wgpu"))
    }

    fn log(&self, r: &log::Record) {
        if self.enabled(r.metadata()) {
            eprintln!("{} {}: {}", r.level(), r.target(), r.args());
        }
    }

    fn flush(&self) {}
}

pub fn run(initial: Option<PathBuf>) {
    let level = std::env::var("RUST_LOG").ok().and_then(|s| s.parse().ok()).unwrap_or(log::LevelFilter::Warn);
    if log::set_logger(&StderrLog).is_ok() {
        log::set_max_level(level);
    }
    gpui_platform::application().run(move |cx: &mut App| {
        let fonts = vec![
            Cow::Borrowed(include_bytes!("../../assets/fonts/IBMPlexSans-Regular.ttf").as_slice()),
            Cow::Borrowed(include_bytes!("../../assets/fonts/IBMPlexSans-SemiBold.ttf").as_slice()),
        ];
        let _ = cx.text_system().add_fonts(fonts);
        cx.on_window_closed(|cx, _| {
            if cx.windows().is_empty() {
                cx.quit();
            }
        })
        .detach();
        let bounds = Bounds::centered(None, size(px(660.), px(640.)), cx);
        let opened = cx.open_window(
            WindowOptions {
                window_bounds: Some(WindowBounds::Windowed(bounds)),
                titlebar: Some(TitlebarOptions { title: Some(window_title().into()), ..Default::default() }),
                app_id: Some("discfw-flasher".into()),
                icon: ::image::load_from_memory(include_bytes!("../../../../packaging/icon.png")).ok().map(|i| Arc::new(i.into_rgba8())),
                window_min_size: Some(size(px(520.), px(460.))),
                ..Default::default()
            },
            |_, cx| {
                cx.new(|cx| {
                    let mut f = Flasher::new(cx);
                    if let Some(p) = &initial {
                        f.action = Action::Install;
                        f.screen = Screen::Source;
                        f.source = Source::File;
                        f.file = f.check(image::open(p));
                    }
                    f
                })
            },
        );
        if let Err(e) = opened {
            eprintln!("discfw-flasher: cannot open a window ({e}); use the command line (discfw-flasher --help)");
            cx.quit();
            return;
        }
        cx.activate(true);
    });
}
