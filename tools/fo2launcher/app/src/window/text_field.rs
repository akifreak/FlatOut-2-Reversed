use std::ops::Range;

use gpui::{
    canvas, div, fill, point, prelude::*, px, rgb, size, Bounds, ClipboardItem, Context,
    CursorStyle, ElementInputHandler, EntityInputHandler, FocusHandle, KeyDownEvent, MouseButton,
    Pixels, Point, Render, ShapedLine, SharedString, TextAlign, TextRun, UTF16Selection, Window,
};

/// A single-line GPUI field for paths and release tags, including platform text input and IME.
pub struct TextField {
    pub text: String,
    pub focus: FocusHandle,
    placeholder: SharedString,
    anchor: usize,
    caret: usize,
    marked: Option<Range<usize>>,
    layout: Option<(ShapedLine, Point<Pixels>)>,
    scroll: Pixels,
}

impl TextField {
    pub fn new(placeholder: &'static str, cx: &mut Context<Self>) -> Self {
        Self {
            text: String::new(),
            focus: cx.focus_handle(),
            placeholder: placeholder.into(),
            anchor: 0,
            caret: 0,
            marked: None,
            layout: None,
            scroll: px(0.),
        }
    }

    pub fn set(&mut self, text: String, window: &Window, cx: &mut Context<Self>) {
        self.text = text;
        self.anchor = self.text.len();
        self.caret = self.anchor;
        self.marked = None;
        self.changed(window, cx);
    }

    fn selection(&self) -> Range<usize> {
        self.anchor.min(self.caret)..self.anchor.max(self.caret)
    }

    fn changed(&self, window: &Window, cx: &mut Context<Self>) {
        window.notify_text_input_changed(&self.focus);
        cx.notify();
    }

    fn select(&mut self, caret: usize, extend: bool, window: &Window, cx: &mut Context<Self>) {
        self.caret = caret;
        if !extend {
            self.anchor = caret;
        }
        window.notify_text_selection_changed(&self.focus);
        cx.notify();
    }

    fn replace(&mut self, range: Range<usize>, text: &str) -> Range<usize> {
        let text = text.trim_end_matches(['\n', '\r']);
        // A pasted multi-line value cannot be a setting line.
        let text = text.replace(['\n', '\r'], " ");
        let inserted = range.start..range.start + text.len();
        self.text.replace_range(range, &text);
        self.anchor = inserted.end;
        self.caret = inserted.end;
        inserted
    }

    fn utf16(&self, offset: usize) -> usize {
        self.text[..offset].encode_utf16().count()
    }

    fn byte(&self, offset: usize) -> usize {
        let mut units = 0;
        for (byte, ch) in self.text.char_indices() {
            units += ch.len_utf16();
            if units > offset {
                return byte;
            }
        }
        self.text.len()
    }

    fn byte_range(&self, range: Range<usize>) -> Range<usize> {
        let start = self.byte(range.start);
        start..self.byte(range.end).max(start)
    }

    fn to_utf16_range(&self, range: &Range<usize>) -> Range<usize> {
        self.utf16(range.start)..self.utf16(range.end)
    }

    fn edit_range(&self, range: Option<Range<usize>>) -> Range<usize> {
        range
            .map(|range| self.byte_range(range))
            .or_else(|| self.marked.clone())
            .unwrap_or_else(|| self.selection())
    }

    fn index_at(&self, position: Point<Pixels>) -> Option<usize> {
        let (line, origin) = self.layout.as_ref()?;
        (line.text.as_str() == self.text).then(|| line.closest_index_for_x(position.x - origin.x))
    }

    fn on_key(&mut self, event: &KeyDownEvent, window: &mut Window, cx: &mut Context<Self>) {
        if event.prefer_character_input {
            return;
        }
        let key = &event.keystroke;
        let selection = self.selection();
        let previous = self.text[..self.caret]
            .char_indices()
            .next_back()
            .map_or(0, |(i, _)| i);
        let next = self.caret
            + self.text[self.caret..]
                .chars()
                .next()
                .map_or(0, char::len_utf8);
        let control = key.modifiers.control && !key.modifiers.alt;
        let extend = key.modifiers.shift;
        match (key.key.as_str(), control) {
            ("a", true) => {
                self.anchor = 0;
                self.select(self.text.len(), true, window, cx);
            }
            ("c" | "x", true) => {
                if !selection.is_empty() {
                    cx.write_to_clipboard(ClipboardItem::new_string(
                        self.text[selection.clone()].into(),
                    ));
                    if key.key == "x" {
                        self.replace(selection, "");
                        self.marked = None;
                        self.changed(window, cx);
                    }
                }
            }
            ("v", true) => {
                if let Some(text) = cx.read_from_clipboard().and_then(|item| item.text()) {
                    self.replace_text_in_range(None, &text, window, cx);
                }
            }
            ("home", _) => self.select(0, extend, window, cx),
            ("end", _) => self.select(self.text.len(), extend, window, cx),
            ("left", _) => {
                let offset = if !extend && !selection.is_empty() {
                    selection.start
                } else {
                    previous
                };
                self.select(offset, extend, window, cx);
            }
            ("right", _) => {
                let offset = if !extend && !selection.is_empty() {
                    selection.end
                } else {
                    next
                };
                self.select(offset, extend, window, cx);
            }
            ("backspace" | "delete", _) => {
                let range = if !selection.is_empty() {
                    selection
                } else if key.key == "backspace" {
                    previous..self.caret
                } else {
                    self.caret..next
                };
                self.replace(range, "");
                self.marked = None;
                self.changed(window, cx);
            }
            _ => return,
        }
        cx.stop_propagation();
    }
}

impl EntityInputHandler for TextField {
    fn text_for_range(
        &mut self,
        range: Range<usize>,
        adjusted: &mut Option<Range<usize>>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<String> {
        let bytes = self.byte_range(range);
        *adjusted = Some(self.to_utf16_range(&bytes));
        Some(self.text[bytes].into())
    }

    fn selected_text_range(
        &mut self,
        _: bool,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<UTF16Selection> {
        Some(UTF16Selection {
            range: self.to_utf16_range(&self.selection()),
            reversed: self.caret < self.anchor,
        })
    }

    fn set_selected_text_range(
        &mut self,
        range: Range<usize>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let bytes = self.byte_range(range);
        self.anchor = bytes.start;
        self.select(bytes.end, true, window, cx);
    }

    fn text_length_utf16(&mut self, _: &mut Window, _: &mut Context<Self>) -> Option<usize> {
        Some(self.utf16(self.text.len()))
    }

    fn marked_text_range(&self, _: &mut Window, _: &mut Context<Self>) -> Option<Range<usize>> {
        self.marked.as_ref().map(|range| self.to_utf16_range(range))
    }

    fn unmark_text(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.marked = None;
        self.changed(window, cx);
    }

    fn replace_text_in_range(
        &mut self,
        range: Option<Range<usize>>,
        text: &str,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        self.replace(self.edit_range(range), text);
        self.marked = None;
        self.changed(window, cx);
    }

    fn replace_and_mark_text_in_range(
        &mut self,
        range: Option<Range<usize>>,
        text: &str,
        selected: Option<Range<usize>>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let inserted = self.replace(self.edit_range(range), text);
        if let Some(selected) = selected {
            let start = self.utf16(inserted.start);
            let end = self.utf16(inserted.end);
            let bytes = self.byte_range(
                start.saturating_add(selected.start).min(end)
                    ..start.saturating_add(selected.end).min(end),
            );
            self.anchor = bytes.start;
            self.caret = bytes.end;
        }
        self.marked = (!inserted.is_empty()).then_some(inserted);
        self.changed(window, cx);
    }

    fn bounds_for_range(
        &mut self,
        range: Range<usize>,
        bounds: Bounds<Pixels>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<Bounds<Pixels>> {
        let (line, origin) = self.layout.as_ref()?;
        let bytes = self.byte_range(range);
        let x1 = line.x_for_index(bytes.start);
        let x2 = line.x_for_index(bytes.end);
        Some(Bounds::new(
            point(origin.x + x1.min(x2), origin.y),
            size((x2 - x1).abs(), bounds.size.height),
        ))
    }

    fn character_index_for_point(
        &mut self,
        point: Point<Pixels>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<usize> {
        self.index_at(point).map(|offset| self.utf16(offset))
    }
}

impl Render for TextField {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let input = cx.entity();
        div()
            .min_w_0()
            .flex_1()
            .rounded_md()
            .border_1()
            .border_color(rgb(0x40516a))
            .focus(|style| style.border_color(rgb(0x63d5c7)))
            .bg(rgb(0x101924))
            .px_3()
            .py_2()
            .track_focus(&self.focus)
            .tab_index(0)
            .cursor(CursorStyle::IBeam)
            .on_key_down(cx.listener(Self::on_key))
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(|field, event: &gpui::MouseDownEvent, window, cx| {
                    window.focus(&field.focus, cx);
                    window.request_virtual_keyboard();
                    if event.click_count == 2 {
                        field.anchor = 0;
                        field.select(field.text.len(), true, window, cx);
                    } else {
                        let offset = field.index_at(event.position).unwrap_or(field.text.len());
                        field.select(offset, event.modifiers.shift, window, cx);
                    }
                }),
            )
            .on_mouse_move(
                cx.listener(|field, event: &gpui::MouseMoveEvent, window, cx| {
                    if let Some(offset) = field.index_at(event.position).filter(|_| {
                        event.pressed_button == Some(MouseButton::Left)
                            && field.focus.is_focused(window)
                    }) {
                        field.select(offset, true, window, cx);
                    }
                }),
            )
            .child(
                canvas(
                    |_, _, _| (),
                    move |bounds, (), window, cx| {
                        input.update(cx, |field, cx| {
                            window.handle_input(
                                &field.focus,
                                ElementInputHandler::new(bounds, input.clone()),
                                cx,
                            );
                            let style = window.text_style();
                            let placeholder = field.text.is_empty();
                            let text = if placeholder {
                                field.placeholder.clone()
                            } else {
                                field.text.clone().into()
                            };
                            let run = TextRun {
                                len: text.len(),
                                font: style.font(),
                                color: if placeholder {
                                    rgb(0x9aabc0).into()
                                } else {
                                    style.color
                                },
                                background_color: None,
                                underline: None,
                                strikethrough: None,
                            };
                            let line = window.text_system().shape_line(
                                text,
                                style.font_size.to_pixels(window.rem_size()),
                                &[run],
                                None,
                            );
                            let caret_x = line.x_for_index(field.caret);
                            let width = (bounds.size.width - px(2.)).max(px(0.));
                            field.scroll = field
                                .scroll
                                .min(caret_x)
                                .max(caret_x - width)
                                .min((line.width - width).max(px(0.)));
                            let origin = bounds.origin - point(field.scroll, px(0.));
                            window.with_content_mask(
                                Some(gpui::ContentMask { bounds }),
                                |window| {
                                    let highlight = |range: Range<usize>, color| {
                                        let start = line.x_for_index(range.start);
                                        let end = line.x_for_index(range.end);
                                        fill(
                                            Bounds::new(
                                                origin + point(start.min(end), px(0.)),
                                                size(
                                                    (end - start).abs().max(px(1.)),
                                                    bounds.size.height,
                                                ),
                                            ),
                                            rgb(color),
                                        )
                                    };
                                    let focused = field.focus.is_focused(window);
                                    if let Some(marked) = &field.marked {
                                        window.paint_quad(highlight(marked.clone(), 0x254655));
                                    }
                                    if focused && !field.selection().is_empty() {
                                        window.paint_quad(highlight(field.selection(), 0x335778));
                                    }
                                    let _ = line.paint(
                                        origin,
                                        bounds.size.height,
                                        TextAlign::Left,
                                        None,
                                        window,
                                        cx,
                                    );
                                    if focused && field.selection().is_empty() {
                                        window.paint_quad(highlight(field.selection(), 0x63d5c7));
                                    }
                                },
                            );
                            field.layout = Some((line, origin));
                        });
                    },
                )
                .w_full()
                .h(px(22.)),
            )
    }
}
