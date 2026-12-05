use gpui::{
    AnyElement, BoxShadow, Bounds, Context, Corners, CursorStyle, Decorations, FontWeight, HitboxBehavior, MAX_BUTTONS_PER_SIDE, MouseButton,
    MouseMoveEvent, PathBuilder, Pixels, Point, ResizeEdge, Size, Tiling, Window, WindowButton, WindowButtonLayout, canvas, div, hsla,
    point, prelude::*, px, transparent_black,
};

use super::{BG, BORDER, FONT, Flasher, PANEL, PANEL_HOVER, TEXT, c, window_title};

const SHADOW: Pixels = px(10.);
const RADIUS: Pixels = px(10.);
const BAR: Pixels = px(38.);

impl Flasher {
    pub(super) fn frame(&mut self, content: impl IntoElement, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let inner = div().id("window").size_full().flex().flex_col().bg(c(BG)).font_family(FONT).text_color(c(TEXT));
        let Decorations::Client { tiling } = window.window_decorations() else {
            window.set_client_inset(px(0.));
            return inner.child(content).into_any_element();
        };
        let radius = |round: bool| if round { RADIUS } else { px(0.) };
        let radii = Corners {
            top_left: radius(!tiling.top && !tiling.left),
            top_right: radius(!tiling.top && !tiling.right),
            bottom_left: radius(!tiling.bottom && !tiling.left),
            bottom_right: radius(!tiling.bottom && !tiling.right),
        };
        window.set_client_inset(SHADOW);
        window.set_client_corner_radii(radii);
        let resizable = window.is_resizable();
        let bar = self.title_bar(radii, window, cx);
        div()
            .id("backdrop")
            .size_full()
            .bg(transparent_black())
            .when(!tiling.top, |d| d.pt(SHADOW))
            .when(!tiling.bottom, |d| d.pb(SHADOW))
            .when(!tiling.left, |d| d.pl(SHADOW))
            .when(!tiling.right, |d| d.pr(SHADOW))
            .when(resizable, |d| {
                d.on_mouse_move(cx.listener(move |this, e: &MouseMoveEvent, window, cx| {
                    let edge = resize_edge(e.position, window.viewport_size(), tiling);
                    if edge != this.edge {
                        this.edge = edge;
                        cx.notify();
                    }
                }))
                .on_mouse_down(MouseButton::Left, move |e, window, _| {
                    if let Some(edge) = resize_edge(e.position, window.viewport_size(), tiling) {
                        window.start_window_resize(edge);
                    }
                })
            })
            .child(
                inner
                    .cursor(CursorStyle::Arrow)
                    .rounded_tl(radii.top_left)
                    .rounded_tr(radii.top_right)
                    .rounded_bl(radii.bottom_left)
                    .rounded_br(radii.bottom_right)
                    .border_color(c(BORDER))
                    .when(!tiling.top, |d| d.border_t_1())
                    .when(!tiling.bottom, |d| d.border_b_1())
                    .when(!tiling.left, |d| d.border_l_1())
                    .when(!tiling.right, |d| d.border_r_1())
                    .when(!tiling.is_tiled(), |d| d.shadow(vec![BoxShadow::new(px(0.), px(0.), hsla(0., 0., 0., 0.4)).blur_radius(SHADOW / 2.)]))
                    .child(bar)
                    .child(content),
            )
            .when(resizable, |d| {
                d.child(
                    canvas(
                        |_, window, _| window.insert_hitbox(Bounds::new(Point::default(), window.viewport_size()), HitboxBehavior::Normal),
                        move |_, hitbox, window, _| {
                            if let Some(edge) = resize_edge(window.mouse_position(), window.viewport_size(), tiling) {
                                window.set_cursor_style(resize_cursor(edge), &hitbox);
                            }
                        },
                    )
                    .size_full()
                    .absolute(),
                )
            })
            .into_any_element()
    }

    fn title_bar(&mut self, radii: Corners<Pixels>, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let layout = cx.button_layout().unwrap_or(WindowButtonLayout {
            left: [None; MAX_BUTTONS_PER_SIDE],
            right: [Some(WindowButton::Minimize), Some(WindowButton::Maximize), Some(WindowButton::Close)],
        });
        let supported = window.window_controls();
        let maximized = window.is_maximized();
        let zoomable = supported.maximize && window.is_resizable();
        let controls = |side: &[Option<WindowButton>; MAX_BUTTONS_PER_SIDE]| {
            div()
                .flex()
                .items_center()
                .gap_2()
                .px_2()
                .on_mouse_down(MouseButton::Left, |_, _, cx| cx.stop_propagation())
                .children(
                    side.iter()
                        .flatten()
                        .filter(|b| match b {
                            WindowButton::Minimize => supported.minimize,
                            WindowButton::Maximize => zoomable,
                            WindowButton::Close => true,
                        })
                        .map(|&b| control(b, maximized)),
                )
        };
        div()
            .id("titlebar")
            .relative()
            .flex_none()
            .h(BAR)
            .w_full()
            .flex()
            .items_center()
            .justify_between()
            .bg(c(PANEL))
            .border_b_1()
            .border_color(c(BORDER))
            .rounded_tl(radii.top_left)
            .rounded_tr(radii.top_right)
            .child(
                div()
                    .absolute()
                    .inset_0()
                    .flex()
                    .items_center()
                    .justify_center()
                    .text_sm()
                    .font_weight(FontWeight::SEMIBOLD)
                    .child(window_title()),
            )
            .child(controls(&layout.left))
            .child(controls(&layout.right))
            .on_mouse_down(MouseButton::Left, cx.listener(|this, _, _, _| this.should_move = true))
            .on_mouse_up(MouseButton::Left, cx.listener(|this, _, _, _| this.should_move = false))
            .on_mouse_down_out(cx.listener(|this, _, _, _| this.should_move = false))
            .on_mouse_move(cx.listener(|this, _, window, _| {
                if this.should_move {
                    this.should_move = false;
                    window.start_window_move();
                }
            }))
            .on_click(move |e, window, _| {
                if zoomable && e.click_count() == 2 {
                    window.zoom_window();
                }
            })
            .when(supported.window_menu, |d| d.on_mouse_down(MouseButton::Right, |e, window, _| window.show_window_menu(e.position)))
            .into_any_element()
    }
}

fn control(button: WindowButton, maximized: bool) -> AnyElement {
    div()
        .id(button.id())
        .size(px(24.))
        .flex()
        .items_center()
        .justify_center()
        .rounded_full()
        .bg(c(PANEL_HOVER))
        .cursor_pointer()
        .hover(|s| s.bg(c(BORDER)))
        .child(canvas(|_, _, _| {}, move |b, _, window, _| paint_glyph(button, maximized, b, window)).size(px(10.)))
        .on_click(move |_, window, cx| {
            cx.stop_propagation();
            match button {
                WindowButton::Minimize => window.minimize_window(),
                WindowButton::Maximize => window.zoom_window(),
                WindowButton::Close => window.remove_window(),
            }
        })
        .into_any_element()
}

fn paint_glyph(button: WindowButton, maximized: bool, b: Bounds<Pixels>, window: &mut Window) {
    let at = |x: f32, y: f32| point(b.origin.x + b.size.width * x, b.origin.y + b.size.height * y);
    let mut p = PathBuilder::stroke(px(1.2));
    match button {
        WindowButton::Minimize => {
            p.move_to(at(0., 0.5));
            p.line_to(at(1., 0.5));
        }
        WindowButton::Maximize if maximized => {
            rect(&mut p, at(0., 0.3), at(0.7, 1.));
            p.move_to(at(0.3, 0.3));
            p.line_to(at(0.3, 0.));
            p.line_to(at(1., 0.));
            p.line_to(at(1., 0.7));
            p.line_to(at(0.7, 0.7));
        }
        WindowButton::Maximize => rect(&mut p, at(0., 0.), at(1., 1.)),
        WindowButton::Close => {
            p.move_to(at(0., 0.));
            p.line_to(at(1., 1.));
            p.move_to(at(1., 0.));
            p.line_to(at(0., 1.));
        }
    }
    if let Ok(path) = p.build() {
        window.paint_path(path, c(TEXT));
    }
}

fn rect(p: &mut PathBuilder, a: Point<Pixels>, b: Point<Pixels>) {
    p.move_to(a);
    p.line_to(point(b.x, a.y));
    p.line_to(b);
    p.line_to(point(a.x, b.y));
    p.close();
}

fn resize_cursor(edge: ResizeEdge) -> CursorStyle {
    match edge {
        ResizeEdge::Top | ResizeEdge::Bottom => CursorStyle::ResizeUpDown,
        ResizeEdge::Left | ResizeEdge::Right => CursorStyle::ResizeLeftRight,
        ResizeEdge::TopLeft | ResizeEdge::BottomRight => CursorStyle::ResizeUpLeftDownRight,
        ResizeEdge::TopRight | ResizeEdge::BottomLeft => CursorStyle::ResizeUpRightDownLeft,
    }
}

fn resize_edge(pos: Point<Pixels>, window: Size<Pixels>, tiling: Tiling) -> Option<ResizeEdge> {
    let corner = SHADOW * 1.5;
    if Bounds::new(Point::default(), window).inset(corner).contains(&pos) {
        return None;
    }
    let (top, bottom) = (pos.y < corner, pos.y > window.height - corner);
    let (left, right) = (pos.x < corner, pos.x > window.width - corner);
    if !tiling.top && top && left {
        Some(ResizeEdge::TopLeft)
    } else if !tiling.top && top && right {
        Some(ResizeEdge::TopRight)
    } else if !tiling.bottom && bottom && left {
        Some(ResizeEdge::BottomLeft)
    } else if !tiling.bottom && bottom && right {
        Some(ResizeEdge::BottomRight)
    } else if !tiling.top && pos.y < SHADOW {
        Some(ResizeEdge::Top)
    } else if !tiling.bottom && pos.y > window.height - SHADOW {
        Some(ResizeEdge::Bottom)
    } else if !tiling.left && pos.x < SHADOW {
        Some(ResizeEdge::Left)
    } else if !tiling.right && pos.x > window.width - SHADOW {
        Some(ResizeEdge::Right)
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use gpui::size;

    #[test]
    fn edges() {
        let w = size(px(600.), px(400.));
        let free = Tiling::default();
        assert_eq!(resize_edge(point(px(300.), px(200.)), w, free), None);
        assert_eq!(resize_edge(point(px(300.), px(12.)), w, free), None);
        assert_eq!(resize_edge(point(px(300.), px(3.)), w, free), Some(ResizeEdge::Top));
        assert_eq!(resize_edge(point(px(597.), px(200.)), w, free), Some(ResizeEdge::Right));
        assert_eq!(resize_edge(point(px(2.), px(398.)), w, free), Some(ResizeEdge::BottomLeft));
        assert_eq!(resize_edge(point(px(590.), px(5.)), w, free), Some(ResizeEdge::TopRight));
        let top = Tiling { top: true, ..free };
        assert_eq!(resize_edge(point(px(300.), px(3.)), w, top), None);
        assert_eq!(resize_edge(point(px(2.), px(3.)), w, top), Some(ResizeEdge::Left));
    }
}
