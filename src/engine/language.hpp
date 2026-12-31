#pragma once
// Language as in the original: index 0..4 in "efgis" (sfa.cfg "language", 0x445b42 → [0x5c3e78], read 0x55b560).
// Depending on it: string tables "%s%s.SDB" with the suffixes en/fr/ge/it/sp (0x538370, table 0x5d0538), library index
// "%s/index%c.dbi" with the letter from "efgis" (0x43c6c5) and the keyboard layout (0x55b4e0). The port chooses the language automatically
// by the existing string table SFA_??.SDB as long as options.cfg has no key "language".
// The port's own texts (things that do not exist in the original, e.g. TCP/IP on the network page) are in one table per language;
// if a translation is missing, English applies. Log lines are English.
#include <array>
#include <span>
#include <string>

namespace sfa::engine {

constexpr int kLanguageCount = 5;
constexpr int kLanguageGerman = 2;
const char* language_sdb_suffix(int lang);   // "en", "fr", "ge", "it", "sp"
char language_letter(int lang);              // 'e', 'f', 'g', 'i', 's'

enum class PortText {
    NetProtocol,       // list entry of the network page
    NetAddress,        // button and window title ADDRESS
    NetPort,           // button and window title PORT
    NetAddressHint,    // hint in the input window
    NetPortHint,
    NetStatus,         // log line, beginning
    NetStatusAddress,  // log line: before the address
    NetStatusPort,     // log line: before the port
    DisplayPage,       // settings page of the alternative display (DisplayOption): title and button
    DisplayLanguage, DisplayFilter, DisplayConsole, DisplayGlow, DisplayNebula, DisplayMilkyWay, DisplaySmoothing, DisplayRounded, DisplayAlert, DisplayYear, DisplayForeign, DisplayFilm, DisplaySideBanks, DisplaySounds,   // their lines
    DisplayAmount,     // slider
    KeysPage,          // overview of keys and console commands of the port (help_lines): title and button
    ItemsPage,         // assignment page of the alternative display (DisplayItem): title and button
    ItemOriginal,      // first choice: original model
    ItemsHint,         // hint: models are added in the launcher
    ItemsOff,          // hint: models are switched off
    ItemsTaken, ItemsSounds, ItemsRejected,   // result of the import: before the count (models, weapon sounds) or before name and reason
    ItemNotArchive, ItemNoModel, ItemUnreadable, ItemStock, ItemMissing, ItemNoGlow,   // reasons; ItemMissing before the file name
    ChoiceOff, ChoiceOn, Choice2x, Choice4x, Choice2285, Choice2288,
    ChoiceAuto, ChoiceEnglish, ChoiceFrench, ChoiceGerman, ChoiceItalian, ChoiceSpanish,   // line language: AUTO, then the language numbers
    WeaponPhasers, WeaponDisruptors, WeaponPhotons, WeaponPlasma,   // weapon displays of the alternative display (TextRun::Weapons)
    Impulse,           // speed display of the alternative display (TextRun::Impulse)
    NavPosition, NavRotation,   // direction pads of the navigation; painted into nav.gfx in the original
    ShieldsDown, ShieldSectorDown, WarpDown,   // red failure message on the main viewer
    Count
};
const std::string& port_text(PortText t, int lang);

// overview page: keys the port adds (fixed, not on the page KEYBOARD) and all console commands; a line without key is a heading
struct HelpLine {
    const char* key;                                  // key in English or command with its arguments, "" = heading
    std::array<const char*, kLanguageCount> text;     // columns as the language numbers
    bool command = false;
};
std::span<const HelpLine> help_lines();
std::string help_key(const HelpLine& line, int lang);   // key names in the language, commands unchanged

} // namespace sfa::engine
