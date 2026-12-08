// SPDX-License-Identifier: Apache-2.0
// The portal menu: a screen (midgard/screen.h) laid out as the game or Midgard designed it, and
// what the player does on it.
#include "midgard/ui/portal_menu.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>

#include "midgard/ui/ui.h"

namespace midgard::ui {
namespace {

std::string encode(const std::string& text) {
    return Rml::StringUtilities::EncodeRml(text);
}

// The first element of a kind (bound as said, if one is: else any of the kind).
const ScreenElement* part(const ScreenDef& screen, const std::string& kind,
                          const std::string& binds = "") {
    const ScreenElement* any = nullptr;
    for (const ScreenElement& e : screen.elements) {
        if (e.kind != kind) continue;
        if (!binds.empty() && e.binds == binds) return &e;
        if (!any) any = &e;
    }
    return binds == "portal:said" ? nullptr : any;  // (a text is only said on if bound)
}

}  // namespace

struct PortalMenu::Impl : Rml::EventListener {
    Ui& ui;
    ScreenDef screen;
    Rml::ElementDocument* document = nullptr;
    std::optional<Choice> chosen;
    std::string name;  // as the game has it
    bool editing = false;
    std::string save_text = "Save";      // ... and while it is edited
    std::string rename_text = "Rename";  // the Rename button's own text

    explicit Impl(Ui& u) : ui(u) {}

    Rml::Element* element(const ScreenElement* e) const {
        return e && document ? document->GetElementById("el-" + e->id) : nullptr;
    }
    Rml::Element* field() const { return element(part(screen, "field", "portal:name")); }
    const ScreenElement* rename_button() const {
        for (const ScreenElement& e : screen.elements)
            if (e.kind == "button" && e.action == "rename") return &e;
        return nullptr;
    }
    void set_button_text(const std::string& text) {
        if (Rml::Element* b = element(rename_button()))
            (b->GetNumChildren() > 0 ? b->GetChild(0) : b)->SetInnerRML(encode(text));
    }
    std::string typed() const {
        Rml::Element* f = field();
        return f ? f->GetAttribute<Rml::String>("value", "") : std::string();
    }

    void start() {
        Rml::Element* f = field();
        if (!f || editing) return;
        editing = true;
        f->RemoveAttribute("disabled");
        f->Focus();
        if (auto* input = dynamic_cast<Rml::ElementFormControlInput*>(f))
            input->SetSelectionRange(0, int(name.size()) + 64);  // (the whole name)
        set_button_text(save_text);
    }
    void finish(const std::string& shown) {
        editing = false;
        if (Rml::Element* f = field()) {
            f->SetAttribute("value", shown);
            f->SetAttribute("disabled", "");
            f->Blur();
        }
        set_button_text(rename_text);
    }

    void ProcessEvent(Rml::Event& event) override {
        const std::string type = event.GetType();
        Rml::Element* target = event.GetTargetElement();
        if (type == "keydown") {
            const int key = event.GetParameter<int>("key_identifier", 0);
            if (key == Rml::Input::KI_ESCAPE) {
                if (editing)
                    finish(name);  // (given up: the name as it was)
                else
                    chosen = Choice{Choice::Kind::Close, {}};
                event.StopPropagation();
            } else if (key == Rml::Input::KI_RETURN && editing && target == field()) {
                chosen = Choice{Choice::Kind::Rename, typed()};
            }
            return;
        }
        if (type != "click") return;
        for (Rml::Element* e = target; e; e = e->GetParentNode()) {
            if (e->HasAttribute("data-portal")) {
                chosen =
                    Choice{Choice::Kind::Travel, e->GetAttribute<Rml::String>("data-portal", "")};
                return;
            }
            const std::string id = e->GetId();
            if (!id.starts_with("el-")) continue;
            const ScreenElement* which = screen.find(id.substr(3));
            if (!which || which->kind != "button") continue;
            if (which->action == "rename") {
                if (editing)
                    chosen = Choice{Choice::Kind::Rename, typed()};  // Save
                else
                    start();
            } else if (which->action == "close") {
                chosen = Choice{Choice::Kind::Close, {}};
            }
            return;
        }
    }
};

PortalMenu::PortalMenu(Ui& ui, const ScreenDef& screen, const std::string& name,
                       const std::vector<Destination>& destinations, const std::string& save_text)
    : impl_(std::make_unique<Impl>(ui)) {
    Impl& m = *impl_;
    m.screen = screen;
    m.name = name;
    m.save_text = save_text;
    if (const ScreenElement* b = m.rename_button()) m.rename_text = b->text;
    m.document = ui.open_text(screen_rml(screen), "midgard://screen/" + screen.id, true);
    if (!m.document) throw UiError("The portal menu's screen couldn't be read");
    m.finish(name);
    // The other portals: a row each (the list's own sample rows replaced).
    if (Rml::Element* list = m.element(part(screen, "list", "portal:destinations"))) {
        std::string rows;
        for (const Destination& d : destinations)
            rows += "<button class=\"row\" data-portal=\"" + encode(d.id) + "\">" + encode(d.name) +
                    (d.place.empty() ? std::string()
                                     : " <span class=\"place\">(" + encode(d.place) + ")</span>") +
                    "</button>";
        if (rows.empty()) rows = "<p class=\"none\">There are no other portals yet.</p>";
        list->SetInnerRML(rows);
    }
    say("");
    m.document->AddEventListener(Rml::EventId::Click, &m);
    m.document->AddEventListener(Rml::EventId::Keydown, &m);
}

PortalMenu::~PortalMenu() {
    Impl& m = *impl_;
    if (!m.document) return;
    m.document->RemoveEventListener(Rml::EventId::Click, &m);
    m.document->RemoveEventListener(Rml::EventId::Keydown, &m);
    m.ui.close(m.document);
    m.ui.context()->Update();  // (the screen goes before its listener does)
}

std::optional<PortalMenu::Choice> PortalMenu::take() {
    return std::exchange(impl_->chosen, std::nullopt);
}

void PortalMenu::say(const std::string& text) {
    if (Rml::Element* said = impl_->element(part(impl_->screen, "text", "portal:said")))
        said->SetInnerRML(encode(text));
}

void PortalMenu::set_name(const std::string& name) {
    impl_->name = name;
    impl_->finish(name);
}

bool PortalMenu::editing() const {
    return impl_->editing;
}

void PortalMenu::start_rename() {
    impl_->start();
}

void PortalMenu::cancel_rename() {
    if (impl_->editing) impl_->finish(impl_->name);
}

Rml::ElementDocument* PortalMenu::document() {
    return impl_->document;
}

}  // namespace midgard::ui
