// SPDX-License-Identifier: Apache-2.0
#include "midgard/ui/screens.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>

#include <RmlUi/Core.h>

#include "midgard/ui/ui.h"

namespace midgard::ui {
namespace {

std::string key(const std::string& screen, const std::string& element) {
    return screen + "/" + element;
}

}  // namespace

struct Screens::Impl : Rml::EventListener {
    Ui& ui;
    ImageLoader images;
    FontLoader fonts;
    std::set<std::string> tried;               // pictures and fonts loaded, or found missing
    std::map<std::string, bool> set_image_ok;  // (save slots' pictures: which loaded)
    struct Open {
        Rml::ElementDocument* document = nullptr;
        std::string rml;  // what it was made from (made again when that changes)
        ScreenDef def;    // its design
        bool pauses = false;
        std::map<std::string, std::string> texts;  // as set on it, by element
        std::map<std::string, double> values;
        std::map<std::string, bool> enabled;
        std::map<std::string, std::vector<hud::ListRow>> rows;  // each list's, as shown
        std::map<std::string, std::string> selected;            // each list's row chosen
        // Just opened, or the game just set a value: RmlUi's sliders say "change" as they lay
        // out (rounding to their step), which isn't the player. Quiet until the next sync.
        bool quiet = true;
    };
    std::map<std::string, Open> open;  // by screen id
    std::vector<std::string> order;    // bottom to top, as last synced
    std::vector<Event> events;

    explicit Impl(Ui& u) : ui(u) {}

    // Which screen, and which of its elements, an RmlUi element is (or is inside).
    bool locate(Rml::Element* target, std::string& screen, const ScreenElement*& element) {
        Rml::ElementDocument* document = target ? target->GetOwnerDocument() : nullptr;
        const auto it = std::find_if(open.begin(), open.end(),
                                     [&](const auto& o) { return o.second.document == document; });
        if (it == open.end()) return false;
        for (Rml::Element* e = target; e; e = e->GetParentNode()) {
            std::string id = e->GetId();
            if (!id.starts_with("el-")) continue;
            id = id.substr(3);
            if (id.ends_with("-box") && !it->second.def.find(id)) id.resize(id.size() - 4);
            if (const ScreenElement* found = it->second.def.find(id)) {
                screen = it->first;
                element = found;
                return true;
            }
        }
        return false;
    }

    // A slider drawn from a design: its thumb and fill follow the value (as percentages of the
    // travel; see slider_fraction in screen.cpp). Nothing for a slider drawn natively.
    static void follow(Rml::Element* input, const ScreenElement& element, double value) {
        Rml::Element* wrapper = input ? input->GetParentNode() : nullptr;
        if (!wrapper) return;
        Rml::Element* mark = wrapper->QuerySelector(".travel > .mark");
        Rml::Element* fill = wrapper->QuerySelector(".travel > .fill");
        if (!mark || !fill) return;
        const double span = element.max - element.min;
        const double percent =
            span > 0.0 ? std::clamp((value - element.min) / span, 0.0, 1.0) * 100.0 : 0.0;
        mark->SetProperty("left", std::to_string(percent) + "%");
        fill->SetProperty("right", std::to_string(100.0 - percent) + "%");
    }

    void ProcessEvent(Rml::Event& event) override {
        std::string screen;
        const ScreenElement* element = nullptr;
        if (!locate(event.GetTargetElement(), screen, element)) return;
        if (event.GetId() == Rml::EventId::Click && element->kind == "list") {
            // (a row: "lr-<list>-<n>", the n-th of the list's rows shown)
            const std::string prefix = "lr-" + element->id + "-";
            for (Rml::Element* e = event.GetTargetElement(); e; e = e->GetParentNode()) {
                const std::string id = e->GetId();
                if (!id.starts_with(prefix)) continue;
                Open& o = open[screen];
                const size_t n = std::strtoul(id.c_str() + prefix.size(), nullptr, 10);
                const auto& rows = o.rows[element->id];
                if (n >= rows.size()) return;
                o.selected[element->id] = rows[n].id;
                mark_selected(o, *element);
                events.push_back({screen, element->id, "select", 0.0, rows[n].id});
                return;
            }
            return;
        }
        if (event.GetId() == Rml::EventId::Change && element->kind == "field") {
            auto* field = dynamic_cast<Rml::ElementFormControl*>(event.GetTargetElement());
            Open& o = open[screen];
            if (!field || o.quiet) return;
            const std::string text = field->GetValue();
            if (o.texts[element->id] == text) return;  // (as the game set it)
            o.texts[element->id] = text;
            events.push_back({screen, element->id, "text", 0.0, text});
            return;
        }
        if (event.GetId() == Rml::EventId::Click) {
            // (a disabled button: nothing)
            Rml::Element* button = open[screen].document->GetElementById("el-" + element->id);
            if (element->kind == "button" && !(button && button->HasAttribute("disabled")))
                events.push_back({screen, element->id, "click", 0.0});
            return;
        }
        if (event.GetId() != Rml::EventId::Change) return;
        double value = 0.0;
        if (element->kind == "slider") {
            value = std::strtod(event.GetParameter<Rml::String>("value", "0").c_str(), nullptr);
            follow(open[screen].document->GetElementById("el-" + element->id), *element, value);
        } else if (element->kind == "check" || element->kind == "option") {
            value = event.GetTargetElement()->HasAttribute("checked") ? 1.0 : 0.0;
        } else {
            return;
        }
        Open& o = open[screen];
        if (o.quiet) return;
        if (const auto v = o.values.find(element->id); v != o.values.end() && v->second == value)
            return;  // (a value the game set)
        o.values[element->id] = value;
        events.push_back({screen, element->id, "change", value});
    }

    // A list's chosen row shows as chosen (the class "selected").
    void mark_selected(Open& o, const ScreenElement& list) {
        const auto& rows = o.rows[list.id];
        const std::string& chosen = o.selected[list.id];
        for (size_t n = 0; n < rows.size(); ++n)
            if (Rml::Element* row =
                    o.document->GetElementById("lr-" + list.id + "-" + std::to_string(n)))
                row->SetClass("selected", rows[n].id == chosen);
    }

    void close(Open& o) {
        if (!o.document) return;
        o.document->RemoveEventListener(Rml::EventId::Click, this);
        o.document->RemoveEventListener(Rml::EventId::Change, this);
        ui.close(o.document);
        o.document = nullptr;
    }

    // Scripts' text and values onto a shown screen (only what changed).
    void apply(const std::string& id, Open& o, const std::map<std::string, std::string>& texts,
               const std::map<std::string, double>& values,
               const std::map<std::string, bool>& enabled,
               const std::map<std::string, std::vector<hud::ListRow>>& lists,
               const std::map<std::string, std::string>& selected) {
        for (const ScreenElement& e : o.def.elements) {
            Rml::Element* el = o.document->GetElementById("el-" + e.id);
            if (!el) continue;
            if (e.kind == "image" && e.binds == "save:thumbnail") {
                // (a save slot's picture: the game says which, as "<slot>@<number>"; it is
                // read as the picture "slot:<that>")
                const auto t = texts.find(key(id, e.id));
                const std::string wanted = t == texts.end() ? std::string() : t->second;
                auto& shown = o.texts[e.id];
                if (shown != wanted) {
                    shown = wanted;
                    const std::string content = "slot:" + wanted;
                    if (!wanted.empty() && images && tried.insert(content).second)
                        set_image_ok[content] =
                            ui.set_image_file(screen_image_name(content), images(content));
                    if (!wanted.empty() && set_image_ok[content])
                        el->SetProperty("decorator", "image(midgard://image/" +
                                                         screen_image_name(content) + " fill)");
                    else
                        el->RemoveProperty("decorator");
                }
                continue;
            }
            if (e.kind == "list") {  // (its rows, made again when they change)
                static const std::vector<hud::ListRow> none;
                const auto l = lists.find(key(id, e.id));
                const std::vector<hud::ListRow>& rows = l == lists.end() ? none : l->second;
                const auto c = selected.find(key(id, e.id));
                const std::string chosen = c == selected.end() ? std::string() : c->second;
                const auto shown = o.rows.find(e.id);
                if (shown == o.rows.end() || shown->second != rows) {
                    o.rows[e.id] = rows;
                    std::string rml;
                    for (size_t n = 0; n < rows.size(); ++n)
                        rml += "<button class=\"row\" id=\"lr-" + rml_escape(e.id) + "-" +
                               std::to_string(n) + "\">" + rml_escape(rows[n].text) + "</button>";
                    el->SetInnerRML(rml);
                    o.selected[e.id] = "\x01";  // (marked again, below)
                }
                if (o.selected[e.id] != chosen) {
                    o.selected[e.id] = chosen;
                    mark_selected(o, e);
                }
                continue;
            }
            // (a check's or an option's box is what's enabled, and ticked)
            Rml::Element* control = el;
            if (e.kind == "check" || e.kind == "option")
                control = o.document->GetElementById("el-" + e.id + "-box");
            if (const auto on = enabled.find(key(id, e.id)); on != enabled.end() && control) {
                const auto now = o.enabled.find(e.id);
                if (now == o.enabled.end() || now->second != on->second) {
                    o.enabled[e.id] = on->second;
                    if (on->second)
                        control->RemoveAttribute("disabled");
                    else
                        control->SetAttribute("disabled", "");
                    control->SetClass("disabled", !on->second);  // (a button's look: the class)
                }
            }
            if (const auto t = texts.find(key(id, e.id)); t != texts.end()) {
                auto& shown = o.texts[e.id];
                if (shown != t->second) {
                    shown = t->second;
                    Rml::Element* into = el;
                    // (a check's text is its second part; a button's, its span)
                    if (e.kind == "check" && el->GetNumChildren() > 1) into = el->GetChild(1);
                    if (e.kind == "button" && el->GetNumChildren() > 0) into = el->GetChild(0);
                    if (e.kind == "field") {  // (its value: what's typed in it)
                        if (auto* field = dynamic_cast<Rml::ElementFormControl*>(el))
                            field->SetValue(t->second);
                    } else if (e.kind != "slider" && e.kind != "panel") {
                        into->SetInnerRML(rml_escape(t->second));
                    }
                }
            }
            if (const auto v = values.find(key(id, e.id)); v != values.end()) {
                const auto now = o.values.find(e.id);
                if (now != o.values.end() && now->second == v->second) continue;
                o.values[e.id] = v->second;
                o.quiet = true;
                if (e.kind == "slider") {
                    el->SetAttribute("value", std::to_string(v->second));
                    follow(el, e, v->second);
                } else if (e.kind == "check" || e.kind == "option") {
                    if (Rml::Element* box = o.document->GetElementById("el-" + e.id + "-box")) {
                        if (v->second != 0.0)
                            box->SetAttribute("checked", "");
                        else
                            box->RemoveAttribute("checked");
                    }
                }
            }
        }
    }
};

Screens::Screens(Ui& ui, ImageLoader images, FontLoader fonts) : impl_(std::make_unique<Impl>(ui)) {
    impl_->images = std::move(images);
    impl_->fonts = std::move(fonts);
}

void load_fonts(Ui& ui, const ScreenDef& screen, const Screens::FontLoader& fonts,
                std::set<std::string>& tried) {
    for (const std::string& font : screen_fonts(screen)) {
        if (!fonts || !tried.insert(font).second) continue;
        // (a font without an italic face: its plain one stands in, upright, so italic text
        // still shows; the UI draws nothing in a style a family has no face for)
        bool has_italic = false;
        std::vector<uint8_t> plain;
        for (auto& [name, bytes] : fonts(font)) {
            std::string lower = name;
            for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
            const bool italic = lower.find("italic") != std::string::npos ||
                                lower.find("oblique") != std::string::npos;
            has_italic = has_italic || italic;
            if (!italic && (plain.empty() || lower.find("bold") == std::string::npos))
                plain = bytes;
            // (a language's font is a fallback too: its characters show in any element)
            ui.add_font(screen_font_family(font), std::move(bytes), italic,
                        font.starts_with("lang:"));
        }
        if (!has_italic && !plain.empty())
            ui.add_font(screen_font_family(font), std::move(plain), true,
                        font.starts_with("lang:"));
    }
}

Screens::~Screens() {
    for (auto& [id, o] : impl_->open) impl_->close(o);
}

void Screens::sync(const std::vector<ScreenDef>& defs, const std::vector<std::string>& shown,
                   const std::map<std::string, std::string>& texts,
                   const std::map<std::string, double>& values,
                   const std::map<std::string, bool>& enabled,
                   const std::map<std::string, std::vector<hud::ListRow>>& lists,
                   const std::map<std::string, std::string>& selected) {
    Impl& s = *impl_;
    const auto def_of = [&](const std::string& id) -> const ScreenDef* {
        for (const ScreenDef& d : defs)
            if (d.id == id) return &d;
        return nullptr;
    };
    for (auto& [id, o] : s.open) o.quiet = false;
    std::vector<std::string> order;
    for (const std::string& id : shown)
        if (def_of(id)) order.push_back(id);
    // Close those no longer shown, or whose design changed.
    for (auto it = s.open.begin(); it != s.open.end();) {
        const ScreenDef* d = def_of(it->first);
        const bool wanted = std::find(order.begin(), order.end(), it->first) != order.end();
        if (!wanted || !d || screen_rml(*d) != it->second.rml) {
            s.close(it->second);
            it = s.open.erase(it);
        } else {
            ++it;
        }
    }
    bool reorder = order != s.order;
    for (const std::string& id : order) {
        if (s.open.contains(id)) continue;
        const ScreenDef& d = *def_of(id);
        // Its pictures first (once each: a missing one is said once).
        for (const std::string& image : screen_images(d)) {
            if (!s.images || !s.tried.insert(image).second) continue;
            if (!s.ui.set_image_file(screen_image_name(image), s.images(image)))
                Rml::Log::Message(Rml::Log::LT_WARNING, "Screen '%s': no picture %s",
                                  d.name.c_str(), image.c_str());
        }
        load_fonts(s.ui, d, s.fonts, s.tried);
        Impl::Open o;
        o.def = d;
        o.rml = screen_rml(d);
        o.pauses = d.pauses;
        o.document = s.ui.open_text(o.rml, "midgard://screen/" + d.id, d.modal);
        if (!o.document) continue;  // (the reason is logged)
        o.document->AddEventListener(Rml::EventId::Click, &s);
        o.document->AddEventListener(Rml::EventId::Change, &s);
        for (const ScreenElement& e : d.elements)
            if (e.kind == "slider" || e.kind == "check" || e.kind == "option")
                o.values[e.id] = e.value;
        s.open.emplace(id, std::move(o));
        reorder = true;
    }
    if (reorder)
        for (const std::string& id : order)
            if (const auto it = s.open.find(id); it != s.open.end())
                it->second.document->PullToFront();
    s.order = order;
    for (auto& [id, o] : s.open) s.apply(id, o, texts, values, enabled, lists, selected);
}

std::vector<Screens::Event> Screens::take_events() {
    return std::exchange(impl_->events, {});
}

bool Screens::pauses() const {
    return std::any_of(impl_->open.begin(), impl_->open.end(),
                       [](const auto& o) { return o.second.pauses; });
}

Rml::ElementDocument* Screens::document(const std::string& screen) const {
    const auto it = impl_->open.find(screen);
    return it == impl_->open.end() ? nullptr : it->second.document;
}

}  // namespace midgard::ui
