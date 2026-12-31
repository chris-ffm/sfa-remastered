#include "engine/mainmenu.hpp"
#include "test.hpp"
#include <algorithm>
#include <array>

using namespace sfa::engine;

TEST("Main menu: ESC follows the cancel target of the button slot") {
    MainMenu m(0, 5);                 // settings: init 0x449670 puts up field 3 and jumps into menu 13
    CHECK(m.current() == 13 && m.set() == 3);
    m.escape();                       // the ESC target in field 3 is menu 17: takes the field away, its handler leads to menu 0
    CHECK(m.current() == 17 && m.set() == 0);
    m.step(-1);
    CHECK(m.current() == 0);
    m.escape();                       // FUN_00447050: ESC in the main menu → quit query (menu 8)
    CHECK(m.current() == 8);
    MainMenu p(1, 0);
    p.escape();                       // field 1: ESC → menu 10, which without a button gives result 4
    CHECK(p.current() == 10 && p.running());
    p.step(-1);
    CHECK(p.result() == 4);
}

TEST("Main menu: a click changes the sub menu or gives a result") {
    MainMenu m(0, 0);
    CHECK(m.click(5).empty());
    CHECK(m.current() == 13 && m.set() == 3 && m.running());
    CHECK(m.slot_active(0));
    m.click(17);                      // BACK
    m.step(-1);
    CHECK(m.current() == 0 && m.set() == 0);
    m.click(5);
    m.click(19);                      // locked
    CHECK(m.current() == 13);
    m.click(1);
    CHECK(m.result() == 3 && m.save_slot() == -1);
    MainMenu n(4, 2);
    n.click(10);
    CHECK(n.result() == 4);
    MainMenu o(4, 2);
    o.click(20);
    CHECK(o.result() == 4);
    MainMenu p(0, 0);
    CHECK(!p.click(0).empty());
}

TEST("Main menu: tables") {
    CHECK(menu_info(0).title_str == 0xe4);
    CHECK(MainMenu(0, 0).button_count() == 8);
    CHECK(MainMenu(3, 17).button_count() == 5);
}

TEST("Main menu: quit query confirms with C, menus 10 and 9 react to keys") {
    MainMenu q(0, 0);
    q.click(8);
    CHECK(q.current() == 8 && q.has_confirm());
    q.step('x');
    CHECK(q.running());
    q.step('C');
    CHECK(q.result() == 0);
    MainMenu w(2, 10);
    w.step(-1);
    CHECK(w.result() == 4);
    MainMenu n(0, 9);
    n.step(-1);                       // the credits run modally
    CHECK(n.current() == 9 && n.credits_active());
    n.step('a');                      // other keys consumed (0x4067b0 ≠ 0x1b)
    CHECK(!n.credits_abort());
    n.step(0x1b);                     // ESC: fade out (0x405d2c), the engine reports the end
    CHECK(n.credits_abort() && n.current() == 9);
    n.end_credits();
    n.step(-1);                       // after that the handler leads to menu 0
    CHECK(n.current() == 0 && n.running());
}

TEST("Main menu: query menus confirm with the button (8 and 18 result 0, 12 result 5)") {
    MainMenu a(1, 18); a.confirm(); CHECK(a.result() == 0);
    MainMenu b(1, 12); b.confirm(); CHECK(b.result() == 5);
    MainMenu c(0, 8); c.confirm(); CHECK(c.result() == 0);
    MainMenu d(0, 5); CHECK(!d.has_confirm()); d.confirm(); CHECK(d.running());
}

TEST("Load menu: list with arrow keys, page keys and enter loads the chosen slot number") {
    MainMenu m(0, 2);
    std::vector<MainMenu::ListEntry> e;
    for (int i = 0; i < 10; ++i) e.push_back({i * 2, "Spiel " + std::to_string(i)});
    m.set_list(e, 4);
    m.step(0x0d);                     // nothing without a choice
    CHECK(m.running());
    m.step(0x150);                    // first choice: entry 0
    CHECK(m.list_selected() == 0);
    m.step(0x150); m.step(0x150);
    CHECK(m.list_selected() == 2);
    m.step(0x151);                    // page down: by the visible lines
    CHECK(m.list_selected() == 6 && m.list_first() == 3);
    m.step(0x14f);
    CHECK(m.list_selected() == 9 && m.list_first() == 6);
    m.step(0x147);
    CHECK(m.list_selected() == 0 && m.list_first() == 0);
    m.list_select(3);
    m.step(0x0d);
    CHECK(m.result() == 1 && m.save_slot() == 6);
}

TEST("Load/save menu: scroll bar of the list (0x50ca90 from 0x448950 / 0x448d30), not during the input") {
    MainMenu m(2, 3);
    std::vector<MainMenu::ListEntry> e;
    for (int i = 0; i < 48; ++i) e.push_back({i, "-------leer-------", false});
    m.set_list(e, 20);                        // maximum 28; track x 231, y 119, height 214, arrows at y 99 and 336
    uint32_t now = 1000;
    m.list_poll(235, 340, true, now);         // arrow down
    CHECK(m.list_first() == 1 && m.list_bar().pressed == 2 && m.list_selected() == -1);
    m.list_poll(235, 340, false, now += 40);
    CHECK(m.list_bar().pressed == 0);
    m.list_poll(235, 300, true, now += 40);   // track below the grip: + 20 lines
    CHECK(m.list_first() == 21);
    m.list_poll(235, 300, false, now += 40);
    m.list_poll(235, 100, true, now += 40);   // arrow up
    CHECK(m.list_first() == 20);
    m.list_poll(235, 100, false, now += 40);
    m.list_select(25); m.step(0x0d);          // input open: the scroll bar rests
    CHECK(m.editing());
    const int f = m.list_first();
    m.list_poll(235, 340, true, now += 40);
    CHECK(m.list_first() == f);
    m.wheel(100, 200, -1);                    // the mouse wheel too
    CHECK(m.list_first() == f);
}

TEST("Load menu: mouse wheel (port addition) rolls 3 lines per notch, only over list or scroll bar") {
    MainMenu m(0, 2);
    std::vector<MainMenu::ListEntry> e;
    for (int i = 0; i < 48; ++i) e.push_back({i, "Spiel " + std::to_string(i)});
    m.set_list(e, 20);
    m.list_select(2);
    m.wheel(100, 200, -2);                    // towards the user: downwards
    CHECK(m.list_first() == 6 && m.list_selected() == 2);
    m.wheel(240, 200, 1);                     // over the scroll bar
    CHECK(m.list_first() == 3);
    m.wheel(300, 200, -1);                    // next to the list: nothing
    CHECK(m.list_first() == 3);
    m.wheel(100, 200, -20);                   // limited to 48 − 20
    CHECK(m.list_first() == 28);
    m.wheel(100, 200, 20);
    CHECK(m.list_first() == 0);

}

TEST("Save menu: name input, overwrite query, cancel") {
    MainMenu m(2, 3);
    std::vector<MainMenu::ListEntry> e;
    for (int i = 0; i < 48; ++i) e.push_back({i, i == 1 ? "Alt" : "-------leer-------", i == 1});
    m.set_list(e, 10);
    m.list_select(0);
    m.step(0x0d);                                 // enter: start input, name empty
    CHECK(m.editing() && m.edit_index() == 0 && m.edit_text().empty());
    for (char c : std::string("Abc")) m.step(c);
    m.step(0x14b); m.step(8);                     // left, backspace deletes "b"
    CHECK(m.edit_text() == "Ac" && m.edit_cursor() == 1);
    m.step(0x153);                                // delete removes "c"
    CHECK(m.edit_text() == "A");
    m.step(0x1b);                                 // ESC aborts, stays in the menu
    CHECK(!m.editing() && m.message() == MainMenu::MsgAborted && m.current() == 3);
    m.list_select(0);
    m.step(0x0d); m.step('X'); m.step(0x0d);      // save into a free slot
    CHECK(m.take_save() == 0 && m.message() == MainMenu::MsgSaved && m.list()[0].name == "X" && m.list()[0].exists);
    CHECK(m.take_save() == -1);
    m.list_select(1);
    m.step(0x0d);
    CHECK(m.edit_text() == "Alt");
    m.step(0x0d);                                 // occupied slot: query
    CHECK(m.confirm_mode() == 1 && m.message() == MainMenu::MsgOverwrite && m.take_save() == -1);
    m.step('n');                                  // NEIN
    CHECK(!m.editing() && m.message() == MainMenu::MsgAborted);
    m.step(0x0d); m.step(0x0d); m.step('j');      // JA
    CHECK(m.take_save() == 1 && m.message() == MainMenu::MsgSaved);
    m.step(0x0d); m.step(0x0d);
    m.confirm_overwrite();                        // button CONFIRM
    CHECK(m.take_save() == 1);
    m.step(0x1b);                                 // without input: ESC leaves the menu through the default target
    CHECK(m.current() != 3);
}

TEST("Mission menu: enter gives result 2 with the script name") {
    MainMenu m(0, 11);
    m.set_list({{0, "Minenkontrolle", true, "m01x.int"}, {1, "Wer nicht wagt", true, "m05x.int"}}, 5);
    m.step(0x150); m.step(0x150);
    m.step(0x0d);
    CHECK(m.result() == 2 && m.result_name() == "m05x.int");
}

TEST("Keyboard page: selection, waiting and ESC back to menu 13") {
    MainMenu m(0, 5);
    m.click(16);
    m.set_key_count(5);
    m.step(0x150); m.step(0x150);
    CHECK(m.current() == 16 && m.key_selected() == 2);
    m.step(0x14d);                    // half a list further, limited to the last entry
    CHECK(m.key_selected() == 4);
    m.step(0x0d);
    CHECK(m.key_waiting());
    m.step(0x1b);                     // in the waiting state the page consumes the key (the engine then aborts)
    CHECK(m.current() == 16);
    m.key_wait(false);
    m.step(0x1b);
    CHECK(m.current() == 13);
}

// action list: every occupied slot of every button field, clicked from the start menu of the field
TEST("Main menu: action list – click target per slot") {
    for (int set = 0; set < 5; ++set) {
        for (int e : button_set(set)) {
            if (e == -1) continue;
            MainMenu m(set, 0);
            m.click(e);
            if (e == 1) CHECK(m.result() == 3 && m.save_slot() == -1);          // NEW GAME = load without slot
            else if (e == 10 || e == 20) CHECK(m.result() == 4);                // WEITER
            else if (e == 5) CHECK(m.current() == 13 && m.set() == 3);          // Settings jumps to VIDEO
            else CHECK(m.current() == e && m.running());                        // others: sub menu
        }
    }
    MainMenu g(0, 0);
    g.click(19);                                                                // menu 19 locked
    CHECK(g.current() == 0);
    MainMenu q(0, 0);
    q.set_enabled(6, false);                                                    // locked without special procedure
    q.click(6);
    CHECK(q.current() == 0);
    MainMenu n(0, 7);                                                           // opening: handler 0x44a0d0 leads to menu 0 at once
    n.step(-1);
    CHECK(n.current() == 0);
    MainMenu w(0, 8);
    w.step('c');
    CHECK(w.result() == 0);                                                     // quit confirmed: result 0
    MainMenu x(0, 12);
    x.step('c');
    CHECK(x.result() == 5);                                                     // restart confirmed: result 5
}

TEST("Slider as the scroll bar widget 0x50ca90: query every 33 ms, step on press, repetition from 500 ms, dragging with grip offset") {
    MainMenu m(0, 5);                                    // SETTINGS → VIDEO (menu 13)
    GameOptions o;
    o.info_seconds = 5.0;
    m.set_options(&o);
    uint32_t t = 1000;
    m.slider_poll(0, 0, false, t);                       // page created
    CHECK(m.current() == 13 && m.slider_pos(1) == 50);
    auto hold = [&](int x, int y, uint32_t ms) { for (uint32_t e = t + ms; t < e; ) { t += 20; m.slider_poll(x, y, true, t); } };
    auto release = [&]() { t += 40; m.slider_poll(0, 0, false, t); };
    hold(270, 340, 40); release();                       // track left of the grip: one step, 5.0 → 4.9
    CHECK(m.slider_value(1) == 49);
    hold(243, 340, 40); release();                       // left arrow
    CHECK(m.slider_value(1) == 48);
    hold(403, 340, 40); release();                       // right arrow
    CHECK(m.slider_value(1) == 49);
    hold(403, 340, 480);                                 // held: up to 500 ms after the press only the one step
    CHECK(m.slider_value(1) == 50);
    hold(403, 340, 400); release();                      // after that one step per query (with 20 ms frames every 40 ms)
    CHECK(m.slider_value(1) == 59);                     // press at query P, repetition at P + 520 … P + 840: 9 steps
    t += 10; m.slider_poll(270, 340, true, t);           // 10 ms after the last query: not queried
    CHECK(m.slider_value(1) == 59);
    release();
    const int tx = 247 + 59 * 143 / 99;                  // grip at the left edge (offset 0) and drag
    hold(tx, 340, 40);
    CHECK(m.slider_value(1) == 59);
    hold(tx + 20, 340, 40);
    CHECK(m.slider_pos(1) == (tx + 20 - 247) * 99 / 143);
    hold(420, 340, 40); release();
    CHECK(m.slider_value(1) == 99);
}

// button fields 0x5c4c30 and ESC targets 0x5c4b90 read from sfad3d.exe (2026-11-20). SAVE GAME (menu 3) is only in fields 2/4,
// which the ground menu opens between the missions (doGroundMenu/goMainStub); the flight menu (domainmenu, field 1) and the start menu (field 0) do not have it.
TEST("Button fields 0x5c4c30/0x5c4b90 as in the exe; saving only in the ground menu between the missions") {
    const std::array<int, 8> sets[5] = {
        {1, 2, 11, 5, 6, 7, 9, 8}, {5, 10, 12, 18, -1, -1, -1, -1}, {2, 4, 11, 3, 5, 10, 8, -1},
        {13, 14, 15, 16, 17, -1, -1, -1}, {2, 4, 11, 3, 5, 20, 8, -1}};
    const std::array<int, 8> aborts[5] = {
        {8, 8, 8, 0, 8, -1, 8, -1}, {10, 10, 10, -1, 10, 10, -1, -1}, {10, 10, 10, 10, 10, 10, -1, 10},
        {17, 17, 17, 17, -1, -1, -1, -1}, {10, 10, 10, 10, 10, 10, -1, 10}};
    for (int k = 0; k < 5; ++k) {
        for (size_t i = 0; i < 8; ++i) {
            CHECK(button_set(k)[i] == sets[k][i]);
            CHECK(abort_targets(k)[i] == aborts[k][i]);
        }
        const bool has_save = std::find(button_set(k).begin(), button_set(k).end(), 3) != button_set(k).end();
        CHECK(has_save == (k == 2 || k == 4));
    }
}

TEST("Menu 20 REPLAY (exe table 0x5c4940, entry 20): label 0xf6, active, in button field 4 on slot 5") {
    CHECK(button_set(4)[5] == 20);
    CHECK(menu_info(20).button_str == 0xf6 && menu_info(20).title_str == 0xf6);
    MainMenu m(4, 0);
    CHECK(m.enabled(20));
}

namespace {
MainMenu cm_menu() {   // mission menu with m30x.int, LOAD leads to menu 19
    MainMenu m(0, 11);
    m.set_list({{0, "Minenkontrolle", true, "m01x.int"}, {1, "Mission erstellen", true, "M30X.INT"}}, 10);
    m.list_select(1);
    m.list_load();
    std::vector<MainMenu::ListEntry> pool;
    for (int i = 0; i < 10; ++i) pool.push_back({i, "Klasse " + std::to_string(i), true, "Lade " + std::to_string(i)});
    m.cm_init(std::move(pool), {7, 7, 17});
    return m;
}
} // namespace

TEST("Menu 19: LOAD of m30x.int (0x44a9f0) opens create mission, init 0x447540") {
    MainMenu m = cm_menu();
    CHECK(m.running() && m.current() == 19);
    CHECK(m.cm_list(2).items.size() == 10 && m.cm_list(2).sel == 0);
    CHECK(m.cm_list(0).items.empty() && m.cm_list(1).items.empty());
    CHECK(m.cm_status() == 0x111 && m.cm_step() == 0);
    CHECK(m.cm_button_visible(1) && m.cm_button_visible(2) && !m.cm_button_visible(3) && !m.cm_button_visible(5));
    CHECK(m.cm_button_visible(6) && !m.cm_button_active(6));   // CONTINUE only with two teams
    m.escape();
    CHECK(m.current() == 19);
}

TEST("Menu 19: add, delete, limit 8 ships (0x447c70)") {
    MainMenu m = cm_menu();
    m.cm_click(2, 3);
    m.cm_button(1);
    m.cm_button(1);
    CHECK(m.cm_list(0).items.size() == 2 && m.cm_list(0).items[1].name == "Klasse 3" && m.cm_list(0).sel == -1);
    for (int i = 0; i < 6; ++i) m.cm_button(2);
    CHECK(m.cm_list(1).items.size() == 6 && m.cm_status() == 0x111);
    m.cm_button(2);
    CHECK(m.cm_list(1).items.size() == 6 && m.cm_status() == 0x11a);
    m.cm_click(0, 1);   // team entry: other lists without selection, DELETE 1 active, DELETE 2 locked
    CHECK(m.cm_list(2).sel == -1 && m.cm_status() == 0x111);
    CHECK(m.cm_button_visible(3) && m.cm_button_active(3) && !m.cm_button_active(4) && !m.cm_button_visible(1));
    m.cm_button(4);
    CHECK(m.cm_list(1).items.size() == 6);
    m.cm_button(3);
    CHECK(m.cm_list(0).items.size() == 1 && m.cm_list(0).sel == 0);
    m.cm_button(3);
    CHECK(m.cm_list(0).items.empty() && m.cm_list(2).sel == 0 && m.cm_button_visible(1));   // team empty: back to the stock
    m.cm_button(1);
    CHECK(m.cm_list(0).items.size() == 1);   // counter below 8 again
}

TEST("Menu 19: CONTINUE in two steps, PREVIOUS, result m30x.int with team fields") {
    MainMenu m = cm_menu();
    m.cm_click(2, 4); m.cm_button(1);
    m.cm_click(2, 7); m.cm_button(2); m.cm_button(2);
    CHECK(m.cm_button_active(6));
    m.cm_button(6);
    CHECK(m.cm_step() == 1 && m.cm_status() == 0x110 && m.cm_list(2).items.empty());
    CHECK(m.cm_list(0).sel == 0 && m.cm_button_visible(5) && !m.cm_button_visible(1) && !m.cm_button_visible(3));
    m.cm_button(5);
    CHECK(m.cm_step() == 0 && m.cm_list(2).items.size() == 10 && m.cm_list(2).sel == 0 && m.cm_list(0).sel == -1 && !m.cm_button_visible(5));
    m.cm_button(6);
    m.cm_click(1, 1);   // own ship in team 2: team 1 loses the selection
    CHECK(m.cm_list(0).sel == -1 && m.cm_status() == 0x110);
    m.cm_button(6);
    CHECK(!m.running() && m.result() == 2 && m.result_name() == "m30x.int");
    CHECK((m.cm_team_result(0) == std::vector<std::string>{"Lade 4", "-1"}));
    CHECK((m.cm_team_result(1) == std::vector<std::string>{"Lade 7", "Lade 7", "1"}));
}

TEST("Menu 19: scroll bar of the stock list (0x50ca90): arrows, holding from 500 ms, track page by page, drag grip") {
    MainMenu m = cm_menu();
    std::vector<MainMenu::ListEntry> pool;
    for (int i = 0; i < 25; ++i) pool.push_back({i, "K" + std::to_string(i), true, "L" + std::to_string(i)});
    m.cm_init(std::move(pool), {7, 7, 17});   // maximum 25 − 17 = 8
    const MenuRect t = MainMenu::cm_track(2);
    CHECK(t.x == 391 && t.y == 138 && t.w == 14 && t.h == 167);
    uint32_t now = 1000;
    m.cm_poll(395, 310, true, now);           // arrow down: press = one step, picture pressed
    CHECK(m.cm_list(2).first == 1 && m.cm_list(2).bar.pressed == 2);
    m.cm_poll(395, 310, true, now += 100);    // no further step before 500 ms
    CHECK(m.cm_list(2).first == 1);
    m.cm_poll(395, 310, true, now += 400);    // from 500 ms one step per query
    CHECK(m.cm_list(2).first == 2);
    m.cm_poll(395, 310, false, now += 40);    // release: picture back
    CHECK(m.cm_list(2).bar.pressed == 0);
    m.cm_poll(395, 120, true, now += 40);     // arrow up
    CHECK(m.cm_list(2).first == 1);
    m.cm_poll(395, 120, false, now += 40);
    m.cm_poll(395, 300, true, now += 40);     // track below the grip: + lines, limited to the maximum
    CHECK(m.cm_list(2).first == 8);
    m.cm_poll(395, 300, false, now += 40);
    m.cm_poll(395, 140, true, now += 40);     // track above the grip: − lines
    CHECK(m.cm_list(2).first == 0);
    m.cm_poll(395, 140, false, now += 40);
    m.cm_poll(395, 145, true, now += 40);     // grab the handle (y 138..151), offset 7
    m.cm_poll(395, 145 + 77, true, now += 40);   // 77 · 8 / 153 → value 4 (0x50d6a0, truncated)
    CHECK(m.cm_list(2).first == 4);
    m.cm_poll(395, 400, true, now += 40);     // beyond the end → maximum
    CHECK(m.cm_list(2).first == 8);
    m.cm_poll(395, 400, false, now += 40);
    m.cm_poll(395, 310, true, now += 10);     // at most every 33 ms
    CHECK(m.cm_list(2).first == 8 && m.cm_list(2).bar.pressed == 0);
    m.cm_poll(395, 120, true, now += 40);
    CHECK(m.cm_list(0).first == 0 && m.cm_list(0).bar.pressed == 0);   // empty team list: nothing to scroll
}

TEST("Menu 19: mouse wheel (port addition) scrolls the list under the mouse") {
    MainMenu c = cm_menu();
    std::vector<MainMenu::ListEntry> pool;
    for (int i = 0; i < 25; ++i) pool.push_back({i, "K" + std::to_string(i), true, "L" + std::to_string(i)});
    c.cm_init(std::move(pool), {7, 7, 17});
    c.wheel(300, 200, -1);                    // Vorratsliste (243, 118, 145 x 207)
    CHECK(c.cm_list(2).first == 3 && c.cm_list(0).first == 0);
}

TEST("Network page (menu 6): lobby request, SETUP, input window ADDRESS/PORT, DEFAULT, ACTION, ESC leaves the page") {
    GameOptions o;
    MainMenu m(0, 0);
    m.set_options(&o);
    m.click(6);
    CHECK(m.current() == 6 && m.net_state() == 0);
    CHECK(m.net_button_visible(0) && m.net_button_visible(2) && !m.net_button_visible(3));
    m.net_button(0);                                        // START GAME: lobby (state 2, stage 2), request to the engine
    CHECK(m.net_state() == 2 && m.running() && m.take_net_lobby_request() == 1 && m.take_net_lobby_request() == 0);
    CHECK(!m.net_button_visible(0) && !m.net_button_visible(8));
    m.net_lobby_done(false, {}, 0x169);                     // PREVIOUS / dropped: back to the protocol page with a message
    CHECK(m.net_state() == 0 && m.net_message() == 0x169 && m.running());
    m.net_button(2);                                        // SETUP → state 1 (0x45b8c4)
    CHECK(m.net_state() == 1 && m.net_button_visible(3) && m.net_button_visible(8) && !m.net_button_visible(2));
    m.net_button(3);                                        // ADDRESS opens the window with the previous text
    CHECK(m.net_edit() == 3 && m.edit_text().empty());
    for (char c : std::string("192.168.100.20")) m.step(c);
    m.step(0x0d);                                           // enter closes and takes over (0x4581b0)
    CHECK(m.net_edit() == 0 && o.net_address == "192.168.100.20" && m.take_net_changed() && !m.take_net_changed());
    m.net_button(4);                                        // PORT: an invalid value leaves the old one
    CHECK(m.edit_text() == "47624");
    for (int i = 0; i < 5; ++i) m.step(8);
    m.step('7'); m.step('0'); m.step('0'); m.step('0'); m.step('0'); m.step('0');
    m.net_button(3);                                        // other window: the open one is closed
    CHECK(m.net_edit() == 3 && o.net_port == 47624 && !m.take_net_changed());
    for (int i = 0; i < 30; ++i) m.step('x');
    CHECK(int(m.edit_text().size()) == MainMenu::kNetMaxText);   // 0x5409b0: 0x14 characters
    m.net_button(7);                                        // DEFAULT: default value, window closed
    CHECK(m.net_edit() == 0 && o.net_address.empty() && o.net_port == kNetDefaultPort && m.take_net_changed());
    m.net_button(4);
    m.step(8); m.step('5');
    m.net_button(8);                                        // ACTION takes over and leads to the protocol page
    CHECK(m.net_state() == 0 && m.net_edit() == 0 && o.net_port == 47625);
    m.escape();                                             // cancel target of slot 4 in field 0: menu 8 (original picture net1)
    CHECK(m.current() == 8);
    m.click(6);
    CHECK(m.net_state() == 0);                              // 0x456a24: state 0 again
}

TEST("Network page: the game start of the lobby ends the menu with result 6 and the script of the scenario (0x449766, 0x44c26e)") {
    MainMenu m(0, 0);
    m.click(6);
    m.net_button(1);   // SPIEL MITMACHEN
    CHECK(m.take_net_lobby_request() == 2);
    m.net_lobby_done(true, "n04.int", 0);
    CHECK(!m.running() && m.result() == 6 && m.result_name() == "n04.int");
}

TEST("Page of the foreign rendering: in the menu only with registered settings, choice and strength per line") {
    std::vector<DisplayOption> none, options = {
        {"a", PortText::DisplayFilter, {PortText::ChoiceOff, PortText::ChoiceOn}, 1, 100},
        {"b", PortText::DisplaySmoothing, {PortText::ChoiceOff, PortText::Choice2x, PortText::Choice4x}, 2, -1}};
    MainMenu m(0, 0);
    m.set_display(&none);
    m.click(5);
    CHECK(m.set() == 3 && m.current() == 13);
    m.set_display(&options);
    CHECK(m.set() == 5 && button_set(5)[4] == kDisplayMenu && button_set(5)[5] == kKeysMenu && button_set(5)[6] == 17);
    m.click(kDisplayMenu);
    CHECK(m.current() == kDisplayMenu && !m.display_option());
    m.set_list({{0, "a"}, {1, "b"}}, 8);
    m.list_select(0);
    CHECK(m.display_slider());
    // slider: centre = 100 %, right stop = 200 %
    const MenuRect r = kDisplaySlider;
    uint32_t t = 1000;
    m.slider_poll(0, 0, false, t);
    CHECK(m.slider_pos(0) == 50);
    m.slider_poll(r.x + 50 * (r.w - 9) / 99 + 2, r.y + 5, true, t += 40);   // grab the handle
    m.slider_poll(r.x + r.w + 40, r.y + 5, true, t += 40);
    CHECK(options[0].amount == 200);
    m.slider_poll(0, 0, false, t += 40);
    m.step(0x14b);                                   // left: 10 % less
    CHECK(options[0].amount == 190);
    m.step(0x0d);                                    // enter: off, the slider rests
    CHECK(options[0].choice == 0 && !m.display_slider() && options[0].amount == 190);
    m.step(0x150);                                   // next line
    CHECK(m.display_option() == &options[1] && !m.display_slider());
    m.step(0x14b);
    CHECK(options[1].choice == 1);
    m.display_choose(7);
    CHECK(options[1].choice == 1);
    m.set_display(&none);                            // rendering switched off: the page disappears
    CHECK(m.set() == 3 && m.current() == 13);
    m.set_display(&options);
    m.click(kDisplayMenu);
    m.step(0x1b);
    CHECK(m.current() == 0 || m.current() == 17);
    CHECK(m.set() == 0);
}

TEST("Overview of keys and commands: the keys scroll, Escape leaves, disappears with the rendering") {
    std::vector<DisplayOption> none, options = {{"a", PortText::DisplayFilter, {PortText::ChoiceOff, PortText::ChoiceOn}, 1, 100}};
    MainMenu m(0, 0);
    m.set_display(&options);
    m.click(5);
    m.click(kKeysMenu);
    CHECK(m.current() == kKeysMenu);
    m.set_list(std::vector<MainMenu::ListEntry>(30, {0, "x"}), 18);
    m.step(0x150); CHECK(m.list_first() == 1);
    m.step(0x151); CHECK(m.list_first() == 12);
    m.step(0x148); CHECK(m.list_first() == 11);
    m.step(0x147); CHECK(m.list_first() == 0);
    m.wheel(kKeysList.x + 200, kKeysList.y + 5, -1); CHECK(m.list_first() > 0);
    m.set_display(&none);
    CHECK(m.set() == 3 && m.current() == 13);
    m.set_display(&options);
    m.click(kKeysMenu);
    m.step(0x1b);
    CHECK(m.set() == 0);
}

TEST("Assignment page of the foreign rendering: entries left, choice right, disappears with the rendering") {
    std::vector<DisplayOption> options = {{"a", PortText::DisplayFilter, {PortText::ChoiceOff, PortText::ChoiceOn}, 1, 100}};
    std::vector<DisplayItem> none, items = {{"s1", "Ship 1", {"Original"}, 0}, {"s2", "Ship 2", {"Original", "a", "b", "c", "d", "e", "f"}, 6}};
    MainMenu m(0, 0);
    m.set_display(&options);
    m.set_items(&none);
    m.click(5);
    CHECK(m.set() == 5);
    m.set_items(&items);
    CHECK(m.set() == 6 && button_set(6)[5] == kItemsMenu && button_set(6)[6] == kKeysMenu && button_set(6)[7] == 17);
    m.click(kItemsMenu);
    CHECK(m.current() == kItemsMenu);
    m.set_list({{0, "1"}, {1, "2"}}, 13);
    m.list_select(0);
    CHECK(m.display_item() == &items[0] && m.item_first() == 0);
    m.step(0x14d);                                   // only the original: no other choice
    CHECK(items[0].choice == 0);
    m.step(0x150);                                   // next entry, its choice is visible
    CHECK(m.display_item() == &items[1] && m.item_first() == 7 - m.item_rows());
    m.step(0x0d);                                    // Enter: in turn
    CHECK(items[1].choice == 0 && m.item_first() == 0);
    m.step(0x14b);
    CHECK(items[1].choice == 0);
    m.item_choose(9);
    CHECK(items[1].choice == 0);
    m.item_choose(3);
    CHECK(items[1].choice == 3);
    items.clear();
    m.set_items(&items);
    CHECK(m.set() == 5 && m.current() == 13 && !m.display_item());
}
