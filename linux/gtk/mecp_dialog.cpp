// SPDX-License-Identifier: GPL-3.0-or-later
#include "mecp_dialog.h"

#include <algorithm>
#include <utility>

#include "ui_util.h"

namespace {

using corehost::MecpMessage;

// The LVGL form's person counts (kMecpPeople): 0 is none.
constexpr uint32_t kPeople[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 20, 30, 50, 100};
constexpr int      kPeopleCount = (int)(sizeof(kPeople) / sizeof(kPeople[0]));
constexpr int      kMayday = 0;    // mecp::SEV_MAYDAY
constexpr int      kRoutine = 3;   // mecp::SEV_ROUTINE, where the form starts
constexpr int      kNoteMaxChars = 120;   // the LVGL form's note
constexpr int      kDrillSends = 3;

// MqttMonitorWindow's: wrapped at a set width, as a dialog is as tall as its
// labels are at its narrowest.
void fixedWrap(Gtk::Label &label, int chars) {
    label.set_xalign(0.0f);
    label.set_line_wrap(true);
    label.set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    label.set_width_chars(chars);
    label.set_max_width_chars(chars);
}

}  // namespace

MecpDialog::MecpDialog(Gtk::Window &parent, const corehost::MecpForm &form,
                       const std::vector<corehost::ChannelInfo> &channels)
    : Gtk::Dialog("MECP", parent, Gtk::DIALOG_MODAL | Gtk::DIALOG_USE_HEADER_BAR), m_form(form) {
    add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    m_go = add_button("_Send", Gtk::RESPONSE_ACCEPT);
    set_default_response(Gtk::RESPONSE_ACCEPT);
    set_resizable(false);

    // The severity starts on routine, never on MAYDAY, as the LVGL form's.
    for (const std::string &s : m_form.severities) m_severity.append(ui::validUtf8(s));
    m_severity.set_active(std::min(kRoutine, (int)m_form.severities.size() - 1));
    m_cat2.append("None");
    for (const corehost::MecpCategory &c : m_form.categories) {
        const Glib::ustring name = ui::validUtf8(std::string(1, c.letter) + "  " + c.name);
        m_cat1.append(name);
        m_cat2.append(name);
    }
    m_cat1.set_active(0);
    m_cat2.set_active(0);
    fillCodes(m_code1, 0);
    m_people.append("None");
    for (int i = 1; i < kPeopleCount; i++) m_people.append(std::to_string(kPeople[i]));
    m_people.set_active(0);
    m_position.append("Attach");
    m_position.append("Don't attach");
    m_position.set_active(m_form.attach ? 0 : 1);
    m_position.set_tooltip_text("This node's GPS fix, or its fixed position, at full precision, and the time");
    m_note.set_max_length(kNoteMaxChars);
    m_note.set_placeholder_text("Optional");
    m_note.set_activates_default(true);
    // The chat's channels; the primary when it has none yet, as the LVGL form.
    int active = 0;
    for (const corehost::ChannelInfo &c : channels) {
        if (c.index == m_form.channel) active = (int)m_slots.size();
        m_slots.push_back(c.index);
        m_names.push_back(c.name);
        m_channel.append(ui::validUtf8(c.name));
    }
    if (m_slots.empty()) {
        m_slots.push_back(0);
        m_names.push_back("Primary");
        m_channel.append("Primary");
    }
    m_channel.set_active(active);

    fixedWrap(m_about, 40);
    m_about.get_style_context()->add_class("cam-dim");
    fixedWrap(m_positionNote, 40);
    m_positionNote.get_style_context()->add_class("cam-dim");

    m_grid.set_column_spacing(12);
    m_grid.set_row_spacing(8);
    addRow(0, m_actionLabel, "_Action", m_action);
    m_grid.attach(m_about, 1, 1, 1, 1);
    addRow(2, m_severityLabel, "Se_verity", m_severity);
    addRow(3, m_cat1Label, "Cate_gory", m_cat1);
    addRow(4, m_code1Label, "C_ode", m_code1);
    addRow(5, m_cat2Label, "2nd catego_ry", m_cat2);
    addRow(6, m_code2Label, "2nd cod_e", m_code2);
    addRow(7, m_peopleLabel, "_Person count", m_people);
    addRow(8, m_positionLabel, "Position & t_ime", m_position);
    m_grid.attach(m_positionNote, 1, 9, 1, 1);
    addRow(10, m_noteLabel, "_Note", m_note);
    addRow(11, m_channelLabel, "C_hannel", m_channel);
    m_page.get_style_context()->add_class("cam-mecp-dialog");
    m_page.pack_start(m_grid, true, true);
    get_content_area()->pack_start(m_page, true, true);
    m_page.show_all();

    m_action.signal_changed().connect([this] {
        if (!m_filling) layout();
    });
    m_severity.signal_changed().connect(sigc::mem_fun(*this, &MecpDialog::layout));
    m_cat1.signal_changed().connect([this] { fillCodes(m_code1, m_cat1.get_active_row_number()); });
    m_cat2.signal_changed().connect([this] {
        if (m_cat2.get_active_row_number() > 0) fillCodes(m_code2, m_cat2.get_active_row_number() - 1);
        layout();
    });
    m_position.signal_changed().connect(sigc::mem_fun(*this, &MecpDialog::layout));
    signal_response().connect(sigc::mem_fun(*this, &MecpDialog::onResponse));
    signal_hide().connect([this] {
        if (m_confirm) m_confirm->hide();
    });
    fillActions(Action::Compose);
    m_action.grab_focus();
}

void MecpDialog::addRow(int row, Gtk::Label &label, const char *text, Gtk::Widget &control) {
    label.set_text_with_mnemonic(text);
    label.set_mnemonic_widget(control);
    label.set_xalign(0.0f);
    control.set_hexpand(true);
    m_grid.attach(label, 0, row, 1, 1);
    m_grid.attach(control, 1, row, 1, 1);
}

void MecpDialog::setBeacon(const corehost::MecpBeacon &beacon) {
    const Action was = action();
    m_form.beacon = beacon;
    fillActions(was);
}

MecpDialog::Action MecpDialog::action() const {
    const int row = m_action.get_active_row_number();
    return row >= 0 && row < (int)m_actions.size() ? m_actions[row] : Action::Compose;
}

int MecpDialog::channel() const {
    const int row = m_channel.get_active_row_number();
    return row >= 0 && row < (int)m_slots.size() ? m_slots[row] : 0;
}

std::string MecpDialog::channelName(int slot) const {
    for (size_t i = 0; i < m_slots.size(); i++)
        if (m_slots[i] == slot) return "#" + m_names[i];
    return "channel " + std::to_string(slot);
}

// The LVGL form's: one beacon at a time, so while one is on the form offers
// only to stop it.
void MecpDialog::fillActions(Action keep) {
    const corehost::MecpBeacon &b = m_form.beacon;
    m_actions = {Action::Compose};
    if (b.on) m_actions.push_back(Action::Stop);
    else m_actions.insert(m_actions.end(), {Action::Beacon, Action::Drill});
    m_filling = true;
    m_action.remove_all();
    int active = 0;
    for (size_t i = 0; i < m_actions.size(); i++) {
        switch (m_actions[i]) {
        case Action::Compose: m_action.append("Compose message"); break;
        case Action::Beacon: m_action.append("Start beacon"); break;
        case Action::Drill: m_action.append("Beacon drill (" + std::to_string(kDrillSends) + " sends)"); break;
        case Action::Stop:
            m_action.append(b.drill ? "Stop beacon drill (" + std::to_string(b.sent) + " of " +
                                          std::to_string(kDrillSends) + " sent)"
                                    : "Stop beacon (" + std::to_string(b.sent) + " sent)");
            break;
        }
        if (m_actions[i] == keep) active = (int)i;
    }
    m_action.set_active(active);
    m_filling = false;
    layout();
}

// mecpFillCodes(): "M01 Injury".
void MecpDialog::fillCodes(Gtk::ComboBoxText &codes, int category) {
    codes.remove_all();
    if (category < 0 || category >= (int)m_form.categories.size()) return;
    for (const corehost::MecpCode &c : m_form.categories[category].codes)
        codes.append(ui::validUtf8(c.label.empty() ? c.code : c.code + " " + c.label));
    codes.set_active(0);
}

void MecpDialog::layout() {
    const Action act = action();
    const bool compose = act == Action::Compose;
    Gtk::Widget *const composeRows[] = {&m_severityLabel, &m_severity, &m_cat1Label, &m_cat1, &m_code1Label,
                                        &m_code1, &m_cat2Label, &m_cat2, &m_peopleLabel, &m_people,
                                        &m_positionLabel, &m_position, &m_noteLabel, &m_note};
    for (Gtk::Widget *w : composeRows) w->set_visible(compose);
    const bool code2 = compose && m_cat2.get_active_row_number() > 0;
    m_code2Label.set_visible(code2);
    m_code2.set_visible(code2);
    m_channelLabel.set_visible(act != Action::Stop);
    m_channel.set_visible(act != Action::Stop);

    const corehost::MecpBeacon &b = m_form.beacon;
    switch (act) {
    case Action::Compose: m_about.set_text(""); break;
    case Action::Beacon:
        m_about.set_text("A MAYDAY, B01, with this node's position and the time, sent now and then every 5 "
                         "minutes, every 15 after 6 hours and every 30 after a day, until it is stopped.");
        break;
    case Action::Drill:
        m_about.set_text("B01 at routine severity, marked as a drill (D01), with this node's position and the "
                         "time: sent three times, 5 minutes apart, and 5 minutes later the drill's end, D03 B03.");
        break;
    case Action::Stop:
        m_about.set_text(ui::validUtf8(b.drill ? "Ends the drill on " + channelName(b.channel) + ", sending D03 B03."
                                               : "Ends the beacon on " + channelName(b.channel) +
                                                     ", sending its cancel, B03: I am OK."));
        break;
    }
    m_about.set_visible(!compose);

    std::string missing;
    if (!m_form.hasPosition && !m_form.hasTime) missing = "There is no position and the clock is not set: neither goes.";
    else if (!m_form.hasPosition) missing = "There is no GPS fix or fixed position: only the time goes.";
    else if (!m_form.hasTime) missing = "The clock is not set: only the position goes.";
    m_positionNote.set_text(missing);
    m_positionNote.set_visible(compose && m_position.get_active_row_number() == 0 && !missing.empty());

    m_go->set_label(act == Action::Stop ? "_Stop" : compose ? "_Send" : "_Start");
    m_go->set_use_underline(true);
    const bool mayday = (compose && m_severity.get_active_row_number() == kMayday) || act == Action::Beacon;
    auto style = m_go->get_style_context();
    style->remove_class(mayday ? "suggested-action" : "destructive-action");
    style->add_class(mayday ? "destructive-action" : "suggested-action");
}

// mecpFormSubmit()'s draft.
MecpMessage MecpDialog::message() const {
    MecpMessage msg;
    msg.severity = m_severity.get_active_row_number();
    const auto code = [this](int category, int row, std::vector<std::string> &out) {
        if (category < 0 || category >= (int)m_form.categories.size()) return;
        const std::vector<corehost::MecpCode> &codes = m_form.categories[category].codes;
        if (row >= 0 && row < (int)codes.size()) out.push_back(codes[row].code);
    };
    code(m_cat1.get_active_row_number(), m_code1.get_active_row_number(), msg.codes);
    if (m_cat2.get_active_row_number() > 0)
        code(m_cat2.get_active_row_number() - 1, m_code2.get_active_row_number(), msg.codes);
    const int people = m_people.get_active_row_number();
    msg.pax = people >= 0 && people < kPeopleCount ? kPeople[people] : 0;
    msg.attach = m_position.get_active_row_number() == 0;
    msg.note = m_note.get_text();
    msg.channel = channel();
    return msg;
}

void MecpDialog::onResponse(int response) {
    if (response != Gtk::RESPONSE_ACCEPT) {
        hide();
        return;
    }
    switch (action()) {
    case Action::Stop:
        hide();
        corehost::stopMecpBeacon();
        return;
    case Action::Drill:
        hide();
        corehost::startMecpBeacon(true, channel());
        return;
    case Action::Beacon: confirmBeacon(channel()); return;
    case Action::Compose: break;
    }
    MecpMessage msg = message();
    if (msg.codes.empty()) return;
    if (msg.severity == kMayday) {
        confirmMayday(std::move(msg));
        return;
    }
    hide();
    corehost::sendMecp(std::move(msg));
}

// mecpFormSubmit()'s question, with what the beacon does.
void MecpDialog::confirmBeacon(int channel) {
    m_confirm = std::make_unique<Gtk::MessageDialog>(*this, "Start a MAYDAY beacon?", false, Gtk::MESSAGE_WARNING,
                                                     Gtk::BUTTONS_NONE, true);
    m_confirm->set_secondary_text(ui::validUtf8(
        "It tells everyone on " + channelName(channel) +
        " that a life is in danger, now and then every 5 minutes, every 15 after 6 hours and every 30 after a "
        "day, until it is stopped. Start it only when one is."));
    m_confirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *start = m_confirm->add_button("_Start Beacon", Gtk::RESPONSE_ACCEPT)) {
        start->get_style_context()->add_class("destructive-action");
    }
    m_confirm->set_default_response(Gtk::RESPONSE_CANCEL);
    m_confirm->signal_response().connect([this, channel](int response) {
        m_confirm->hide();
        if (response != Gtk::RESPONSE_ACCEPT) return;
        hide();
        corehost::startMecpBeacon(false, channel);
    });
    m_confirm->show();
}

// As ChatView asks before a MAYDAY typed in the composer.
void MecpDialog::confirmMayday(MecpMessage msg) {
    m_confirm = std::make_unique<Gtk::MessageDialog>(*this, "Send a MAYDAY?", false, Gtk::MESSAGE_WARNING,
                                                     Gtk::BUTTONS_NONE, true);
    m_confirm->set_secondary_text("It tells everyone in range that a life is in danger. Send it only when one is.");
    m_confirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *send = m_confirm->add_button("_Send MAYDAY", Gtk::RESPONSE_ACCEPT)) {
        send->get_style_context()->add_class("destructive-action");
    }
    m_confirm->set_default_response(Gtk::RESPONSE_CANCEL);
    m_confirm->signal_response().connect([this, msg = std::move(msg)](int response) {
        m_confirm->hide();
        if (response != Gtk::RESPONSE_ACCEPT) return;
        hide();
        corehost::sendMecp(msg);
    });
    m_confirm->show();
}
