#include "engine/language.hpp"

#include <array>

namespace sfa::engine {

namespace {
constexpr const char* kSuffix[kLanguageCount] = {"en", "fr", "ge", "it", "sp"};   // 0x5d0538
constexpr char kLetter[kLanguageCount + 1] = "efgis";                               // 0x5c37a8

// columns as the language numbers: English, French, German, Italian, Spanish; empty = English.
// network page only with characters that the menu fonts of the CD have (no "ó")
const std::array<std::array<std::string, kLanguageCount>, size_t(PortText::Count)> kTexts{{
    {"TCP/IP", "TCP/IP", "TCP/IP", "TCP/IP", "TCP/IP"},
    {"ADDRESS", "ADRESSE", "ADRESSE", "INDIRIZZO", "DIRECCION"},
    {"PORT", "PORT", "PORT", "PORTA", "PUERTO"},
    {"Enter address", "Entrez l'adresse", "Adresse eingeben", "Inserisci indirizzo", "Introduce la direccion"},
    {"Enter port", "Entrez le port", "Port eingeben", "Inserisci porta", "Introduce el puerto"},
    {"Current protocol TCP/IP:", "Protocole actuel TCP/IP :", "Derzeitiges Protokoll TCP/IP:", "Protocollo attuale TCP/IP:", "Protocolo actual TCP/IP:"},
    {"Address", "Adresse", "Adresse", "Indirizzo", "Direccion"},
    {"Port", "Port", "Port", "Porta", "Puerto"},
    {"REMASTER", "REMASTER", "REMASTER", "REMASTER", "REMASTER"},
    {"Language", "Langue", "Sprache", "Lingua", "Idioma"},
    {"Image filter", "Filtre d'image", "Bildfilter", "Filtro immagine", "Filtro de imagen"},
    {"Console lighting", "Éclairage des consoles", "Konsolenlicht", "Luce delle console", "Luz de las consolas"},
    {"Glow", "Halo lumineux", "Lichtschein", "Bagliore", "Resplandor"},
    {"Nebula", "Nébuleuse", "Raumnebel", "Nebulosa", "Nebulosa"},
    {"Milky Way", "Voie lactée", "Milchstraße", "Via Lattea", "Vía Láctea"},
    {"Anti-aliasing", "Anticrénelage", "Kantenglättung", "Antialiasing", "Suavizado de bordes"},
    {"Rounded models", "Modèles arrondis", "Runde Modelle", "Modelli arrotondati", "Modelos redondeados"},
    {"Alert lighting", "Éclairage d'alerte", "Alarmlicht", "Luci d'allarme", "Luz de alerta"},
    {"Simulator year", "Année du simulateur", "Simulatorzeit", "Anno del simulatore", "Año del simulador"},
    {"BC models", "Modèles BC", "BC-Modelle", "Modelli BC", "Modelos BC"},
    {"Film lighting", "Éclairage de film", "Filmlicht", "Luce da film", "Luz de cine"},
    {"Side phaser banks", "Phaseurs latéraux", "Seitenbänke", "Phaser laterali", "Fásers laterales"},
    {"New weapon sounds", "Nouveaux sons d'armes", "Neue Waffenklänge", "Nuovi suoni delle armi", "Nuevos sonidos de armas"},
    {"STRENGTH", "INTENSITÉ", "STÄRKE", "INTENSITÀ", "INTENSIDAD"},
    {"COMMANDS", "COMMANDES", "BEFEHLE", "COMANDI", "COMANDOS"},
    {"MODELS", "MODÈLES", "MODELLE", "MODELLI", "MODELOS"},
    {"Original", "Original", "Original", "Originale", "Original"},
    {"Add more models in the launcher under Ship models.", "Ajoutez des modèles dans le lanceur, sous Ship models.", "Weitere Modelle im Startfenster unter Ship models.", "Altri modelli nella finestra iniziale, sotto Ship models.", "Más modelos en la ventana de inicio, en Ship models."},
    {"BC models are switched off (REMASTER page).", "Les modèles BC sont désactivés (page REMASTER).", "BC-Modelle sind ausgeschaltet (Seite REMASTER).", "I modelli BC sono disattivati (pagina REMASTER).", "Los modelos BC están desactivados (página REMASTER)."},
    {"Models added:", "Modèles ajoutés :", "Modelle übernommen:", "Modelli aggiunti:", "Modelos añadidos:"},
    {"Weapon sounds added:", "Sons d'armes ajoutés :", "Waffenklänge übernommen:", "Suoni delle armi aggiunti:", "Sonidos de armas añadidos:"},
    {"Rejected:", "Refusé :", "Abgelehnt:", "Rifiutato:", "Rechazado:"},
    {"not a ZIP archive", "pas une archive ZIP", "kein ZIP-Archiv", "non è un archivio ZIP", "no es un archivo ZIP"},
    {"no BC model (*.nif) inside", "aucun modèle BC (*.nif)", "kein BC-Modell (*.nif) enthalten", "nessun modello BC (*.nif)", "sin modelo BC (*.nif)"},
    {"not readable", "illisible", "nicht lesbar", "non leggibile", "ilegible"},
    {"model from the original game", "modèle du jeu d'origine", "Modell aus dem Originalspiel", "modello del gioco originale", "modelo del juego original"},
    {"texture missing:", "texture manquante :", "Textur fehlt:", "texture mancante:", "falta la textura:"},
    {"no light mask", "sans masque lumineux", "ohne Leuchtmaske", "senza maschera luminosa", "sin máscara de luz"},
    {"OFF", "ARRÊT", "AUS", "SPENTO", "APAGADO"},
    {"ON", "MARCHE", "AN", "ACCESO", "ENCENDIDO"},
    {"2x", "2x", "2-FACH", "2x", "2x"},
    {"4x", "4x", "4-FACH", "4x", "4x"},
    {"2285", "2285", "2285", "2285", "2285"},
    {"2288", "2288", "2288", "2288", "2288"},
    {"AUTO", "AUTO", "AUTO", "AUTO", "AUTO"},
    {"ENGLISH", "ENGLISH", "ENGLISH", "ENGLISH", "ENGLISH"},   // language names in their own language
    {"FRANÇAIS", "FRANÇAIS", "FRANÇAIS", "FRANÇAIS", "FRANÇAIS"},
    {"DEUTSCH", "DEUTSCH", "DEUTSCH", "DEUTSCH", "DEUTSCH"},
    {"ITALIANO", "ITALIANO", "ITALIANO", "ITALIANO", "ITALIANO"},
    {"ESPAÑOL", "ESPAÑOL", "ESPAÑOL", "ESPAÑOL", "ESPAÑOL"},
    {"PHASERS", "PHASEURS", "PHASER", "PHASER", "FÁSERES"},
    {"DISRUPTORS", "DISRUPTEURS", "DISRUPTOREN", "DISGREGATORI", "DISRUPTORES"},
    {"PHOTONS", "PHOTONS", "PHOTONEN", "FOTONICI", "FOTONES"},
    {"PLASMA", "PLASMA", "PLASMA", "PLASMA", "PLASMA"},
    {"IMPULSE", "IMPULSION", "IMPULS", "IMPULSO", "IMPULSO"},
    {"POSITION", "POSITION", "POSITION", "POSIZIONE", "POSICIÓN"},
    {"ROTATION", "ROTATION", "ROTATION", "ROTAZIONE", "ROTACIÓN"},
    {"Shields down", "Boucliers hors service", "Schilde ausgefallen", "Scudi fuori uso", "Escudos averiados"},
    {"Shield sector down", "Secteur de bouclier hors service", "Schildsektor ausgefallen", "Settore scudi fuori uso", "Sector de escudo averiado"},
    {"Warp down", "Distorsion hors service", "Warp ausgefallen", "Curvatura fuori uso", "Curvatura averiada"},
}};

constexpr HelpLine kHelpLines[] = {
    {"", {"KEYS OF THE REMASTER", "TOUCHES DU REMASTER", "TASTEN DES REMASTERS", "TASTI DEL REMASTER", "TECLAS DEL REMASTER"}},
    {"Shift+F2", {"Camera move", "Mouvement de caméra", "Kamerafahrt", "Movimento di camera", "Toma de cámara"}},
    {"Shift+F3", {"Chase view", "Vue de poursuite", "Verfolgersicht", "Vista inseguimento", "Vista de persecución"}},
    {"Shift+F4", {"Original / BC models", "Modèles originaux / BC", "Original- / BC-Modelle", "Modelli originali / BC", "Modelos originales / BC"}},
    {"Zoom key", {"Zoom to target (hold)", "Zoom sur la cible (tenir)", "Zoom zum Ziel (halten)", "Zoom sul bersaglio (tenere)", "Zoom al blanco (mantener)"}},
    {"Mouse L", {"Fire phasers", "Tirer aux phaseurs", "Phaser feuern", "Fuoco phaser", "Disparar fásers"}},
    {"Mouse R", {"Fire torpedoes", "Lancer des torpilles", "Torpedos feuern", "Lancia siluri", "Lanzar torpedos"}},
    {"Shift+F9", {"Original / remaster", "Original / remaster", "Original / Remaster", "Originale / remaster", "Original / remaster"}},
    {"Shift+F10", {"Full screen", "Plein écran", "Vollbild", "Schermo intero", "Pantalla completa"}},
    {"Shift+F12", {"Console", "Console", "Konsole", "Console", "Consola"}},
    {"Ctrl+F5", {"Save mission state", "Sauver la mission", "Missionsstand sichern", "Salva la missione", "Guardar la misión"}},
    {"Ctrl+F9", {"Restore mission state", "Restaurer la mission", "Missionsstand laden", "Ripristina la missione", "Restaurar la misión"}},
    {"", {"CONSOLE: SHIP", "CONSOLE : VAISSEAU", "KONSOLE: SCHIFF", "CONSOLE: NAVE", "CONSOLA: NAVE"}},
    {"god [on|off]", {"Invulnerable", "Invulnérable", "Unverwundbar", "Invulnerabile", "Invulnerable"}, true},
    {"ships", {"List all ships", "Lister les vaisseaux", "Alle Schiffe auflisten", "Elenca le navi", "Listar las naves"}, true},
    {"pos", {"Own position", "Position actuelle", "Eigene Position", "Posizione attuale", "Posición propia"}, true},
    {"tp X Y Z", {"Move to a place", "Aller à un point", "An einen Ort versetzen", "Vai a un punto", "Ir a un punto"}, true},
    {"tp SHIP", {"Move to a ship (number)", "Aller à un vaisseau (n°)", "Zu einem Schiff (Nummer)", "Vai a una nave (numero)", "Ir a una nave (número)"}, true},
    {"tp SYSTEM", {"Move to a system", "Aller à un système", "In ein System versetzen", "Vai a un sistema", "Ir a un sistema"}, true},
    {"near [DISTANCE]", {"Move to the target", "Aller près de la cible", "Zum Ziel versetzen", "Vai vicino al bersaglio", "Ir junto al blanco"}, true},
    {"target SHIP", {"Choose target", "Choisir la cible", "Ziel wählen", "Scegli il bersaglio", "Elegir blanco"}, true},
    {"warp [SYSTEM]", {"Warp", "Distorsion", "Warp", "Curvatura", "Curvatura"}, true},
    {"power [SHIP]", {"Power grid", "Réseau d'énergie", "Energienetz", "Rete energetica", "Red de energía"}, true},
    {"sidebanks [DEG]", {"Angle of side phasers", "Angle phaseurs latéraux", "Winkel der Seitenbänke", "Angolo phaser laterali", "Ángulo fásers laterales"}, true},
    {"", {"CONSOLE: VIEW", "CONSOLE : VUE", "KONSOLE: ANSICHT", "CONSOLE: VISTA", "CONSOLA: VISTA"}},
    {"view NAME", {"main, full, outside", "main, full, outside", "main, full, outside", "main, full, outside", "main, full, outside"}, true},
    {"radar 0-3", {"Radar display", "Affichage radar", "Radaranzeige", "Schermo radar", "Pantalla de radar"}, true},
    {"shot [NAME] [SEC]", {"Camera move, list", "Mouvement de caméra, liste", "Kamerafahrt, Liste", "Movimento camera, elenco", "Toma de cámara, lista"}, true},
    {"shot warp on|off", {"Camera during warp", "Caméra en distorsion", "Kamera beim Warp", "Camera in curvatura", "Cámara en curvatura"}, true},
    {"chase NAME VALUE", {"Adjust chase view", "Régler la poursuite", "Verfolgersicht einstellen", "Regola inseguimento", "Ajustar persecución"}, true},
    {"chase reset", {"Default chase view", "Poursuite par défaut", "Verfolgersicht Standard", "Inseguimento standard", "Persecución estándar"}, true},
    {"ring off|fade|stay", {"Rings of the target", "Anneaux de la cible", "Ringe am Ziel", "Anelli del bersaglio", "Anillos del blanco"}, true},
    {"fps", {"Frame rate", "Images par seconde", "Bildrate", "Fotogrammi al secondo", "Imágenes por segundo"}, true},
    {"bench [SEC] [gpu]", {"Measure performance", "Mesurer les performances", "Leistung messen", "Misura le prestazioni", "Medir el rendimiento"}, true},
    {"", {"CONSOLE: MISSION", "CONSOLE : MISSION", "KONSOLE: MISSION", "CONSOLE: MISSIONE", "CONSOLA: MISIÓN"}},
    {"objectives", {"Mission objectives", "Objectifs de mission", "Missionsziele", "Obiettivi missione", "Objetivos de misión"}, true},
    {"score [VALUE]", {"Show or set score", "Voir ou fixer le score", "Punkte zeigen, setzen", "Mostra o fissa i punti", "Ver o fijar puntos"}, true},
    {"triggers", {"Active triggers", "Déclencheurs actifs", "Aktive Auslöser", "Trigger attivi", "Disparadores activos"}, true},
    {"scripts", {"Running scripts", "Scripts actifs", "Laufende Skripte", "Script attivi", "Scripts activos"}, true},
    {"call SCRIPT PROC", {"Call a procedure", "Appeler une procédure", "Prozedur aufrufen", "Chiama una procedura", "Llamar un procedimiento"}, true},
    {"", {"CONSOLE: KEYBOARD", "CONSOLE : CLAVIER", "KONSOLE: TASTATUR", "CONSOLE: TASTIERA", "CONSOLA: TECLADO"}},
    {"action NO", {"Carry out an action", "Exécuter une action", "Aktion ausführen", "Esegui un'azione", "Ejecutar una acción"}, true},
    {"keys [ACTION]", {"Show bindings", "Voir les touches", "Belegung zeigen", "Mostra i tasti", "Ver las teclas"}, true},
    {"bind ACTION KEY", {"Assign a key", "Affecter une touche", "Taste zuordnen", "Assegna un tasto", "Asignar una tecla"}, true},
    {"unbind ACTION", {"Remove a key", "Retirer une touche", "Zuordnung lösen", "Togli un tasto", "Quitar una tecla"}, true},
    {"keys_save [FILE]", {"Save bindings", "Sauver les touches", "Belegung speichern", "Salva i tasti", "Guardar las teclas"}, true},
    {"keys_load [FILE]", {"Load bindings", "Charger les touches", "Belegung laden", "Carica i tasti", "Cargar las teclas"}, true},
    {"keys_default", {"Default bindings", "Touches par défaut", "Standardbelegung", "Tasti standard", "Teclas estándar"}, true},
    {"layout 0-4", {"Keyboard layout", "Type de clavier", "Tastaturlayout", "Tipo di tastiera", "Tipo de teclado"}, true},
    {"", {"CONSOLE: GENERAL", "CONSOLE : GÉNÉRAL", "KONSOLE: ALLGEMEIN", "CONSOLE: GENERALE", "CONSOLA: GENERAL"}},
    {"help", {"Help", "Aide", "Hilfe", "Aiuto", "Ayuda"}, true},
    {"cmdlist", {"Names of all commands", "Noms des commandes", "Namen aller Befehle", "Nomi dei comandi", "Nombres de comandos"}, true},
    {"clear", {"Clear the console", "Vider la console", "Konsole leeren", "Svuota la console", "Vaciar la consola"}, true},
    {"quit", {"Quit the game", "Quitter le jeu", "Spiel beenden", "Esci dal gioco", "Salir del juego"}, true},
};
} // namespace

std::span<const HelpLine> help_lines() { return kHelpLines; }

std::string help_key(const HelpLine& line, int lang) {
    static constexpr struct { const char* english; std::array<const char*, kLanguageCount> text; } kNames[] = {
        {"Shift", {"Shift", "Maj", "Umschalt", "Maiusc", "Mayús"}},
        {"Ctrl", {"Ctrl", "Ctrl", "Strg", "Ctrl", "Ctrl"}},
        {"Mouse L", {"Left mouse button", "Clic gauche", "Linke Maustaste", "Clic sinistro", "Clic izquierdo"}},
        {"Mouse R", {"Right mouse button", "Clic droit", "Rechte Maustaste", "Clic destro", "Clic derecho"}},
        {"Zoom key", {"Z", "W", "Y", "Z", "Z"}},   // the same place on the keyboard of each country
    };
    std::string key = line.key;
    if (line.command) return key;
    for (const auto& n : kNames)
        if (const std::string e = n.english; key.rfind(e, 0) == 0) return n.text[size_t(lang < 0 || lang >= kLanguageCount ? 0 : lang)] + key.substr(e.size());
    return key;
}

const char* language_sdb_suffix(int lang) { return kSuffix[lang >= 0 && lang < kLanguageCount ? lang : kLanguageGerman]; }
char language_letter(int lang) { return kLetter[lang >= 0 && lang < kLanguageCount ? lang : kLanguageGerman]; }

const std::string& port_text(PortText t, int lang) {
    const auto& row = kTexts[size_t(t)];
    if (lang < 0 || lang >= kLanguageCount) lang = 0;
    return row[size_t(lang)].empty() ? row[0] : row[size_t(lang)];
}

} // namespace sfa::engine
