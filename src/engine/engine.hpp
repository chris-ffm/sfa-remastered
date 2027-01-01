#pragma once
// Game engine: scripts (src/script) + display, windows, regions, keys and timers.
// The methods of the class Engine are spread over source files by topic (overview: CLAUDE.md, section on the layout of src/engine):
// core in src/engine/*.cpp, script commands in script_ops/, story in story/, space in space/, bridge stations in stations/, main menu in menu/.
#include "engine/chase_view.hpp"
#include "data/damage_areas.hpp"
#include "data/shipdef.hpp"
#include "data/screendef.hpp"
#include "data/starsystem.hpp"
#include "data/stringdb.hpp"
#include "game/ship_systems.hpp"
#include "game/collision.hpp"
#include "game/corona.hpp"
#include "game/tractor_beam.hpp"
#include "game/damage.hpp"
#include "game/shield_flash.hpp"
#include "game/combat.hpp"
#include "game/flight.hpp"
#include "game/ai_avoid.hpp"
#include "game/net_track.hpp"
#include "game/ai_attack_plan.hpp"
#include "game/ai_agent.hpp"
#include "game/ai_learning.hpp"
#include "game/attack_points.hpp"
#include "game/power.hpp"
#include "game/shipmodel.hpp"
#include "game/warp_plan.hpp"
#include "game/starfield.hpp"
#include "game/debris.hpp"
#include "game/particles.hpp"
#include "game/explosion.hpp"
#include "render/scene.hpp"
#include "formats/font.hpp"
#include "formats/image.hpp"
#include "formats/acm.hpp"
#include "formats/mve.hpp"
#include <bitset>
#include <memory>
#include "formats/lwo.hpp"
#include "script/vm.hpp"

#include <fstream>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "engine/keymap.hpp"
#include "engine/language.hpp"
#include "engine/netlobby.hpp"
#include "engine/netgame.hpp"
#include "engine/mainmenu.hpp"
#include "engine/music.hpp"
#include "engine/navigation.hpp"
#include "engine/savegame.hpp"
#include "engine/text_layer.hpp"

namespace sfa::engine {

struct Window { int x = 0, y = 0, w = 640, h = 480; };

struct HudPane;   // drawing area of the cockpit displays (hud.cpp)

struct Region {
    std::string name, window;
    std::vector<std::pair<int, int>> pts;     // window coordinates
    script::Script* owner = nullptr;
    int proc[4] = {0, 0, 0, 0};                // enter, leave, button down, button up (order partly assumed)
    bool inside = false;
};

struct ShipInst {
    data::ShipDef def;
    formats::Lwo model;          // composed model (level of detail 0 / high level of detail)
    std::shared_ptr<const formats::Lwo> whole;   // port addition: model before the first part was severed, for the ship plan of the alternative display
    struct LodModel { std::string kind; float min_dist = 0.f; formats::Lwo model; };
    std::vector<LodModel> lods;  // levels of detail ship+0x3f4[i≥1] (ascending by min_dist, 0x5149dc)
    std::string object_dir;      // loadobject: objects/<dir> (object list 0x4683d0, not ship list); for the display only
    double grow = 1;             // port addition set_true_station_size: factor of the model against the original
    double grown = 0;            // port addition set_true_station_size: by this factor radius is larger than in the original (0 = unchanged)
    double radius = 0;           // ship radius ship+0x3b0 (game::model_radius, collisions)
    game::Box box;               // box of the main body +0xe0/+0xec (0x57bea0, game::model_box), ship against ship
    formats::Lwo shield_model;   // shield hull ships/<ID>/shield.lwb (ship+0x278, 0x515245); empty = none
    double shield_radius = 0;    // radius of the shield node (+0x30, 0x57be70 in 0x50f1b0)
    std::optional<game::ShieldFlashHull> shield_flash;   // shield flashes ship+0x278 (0x50f1b0 with <hull>.sld); empty = no hull/.sld
    std::vector<int> shield_seg; // polygon of the shield hull → segment resource through the surface name (ship+0x39c/+0x3a4); empty = no table
    mutable bool nebula_noise = false;   // [ship+0x404] ≠ −1: nebula noise has triggered (0x50fb30)
    data::DamageAreas zones;     // hit zones ships/<ID>/<ID>.dmg (setupDamageAreas 0x5159f0); empty = no zones, hull hits without effect
    std::vector<game::AttackPoint> attack_points;              // ships/<ID>/<ID>.atk (0x4fcac0 → 0x4fcf90); empty = no file
    std::vector<std::vector<game::AreaEntry>> res_areas;      // hit zone entries per resource (res+0x24, 0x516680)
    std::vector<std::vector<game::AreaEntry>> sys_areas;      // the same per system (system+0x48, 0x516790)
    std::string name;            // display name (shipname)
    bool net = false;            // +0x1d0 bit 1: ship of a net player (netaddship 0x4657b0)
    bool net_remote = false;     // ship of another computer: without AI, position from message 0x0c (controller +0x178, 0x4c4430)
    std::optional<game::NetTrack> net_track;   // net controller +0x178: created with the first status report (0x4aaf60 → 0x4ab1a0)
    std::string system;          // name of the star system in which the ship is
    game::CombatState combat;
    game::PowerNet power;        // power grid (generators → conduits → resources, game/power.hpp); connected: impulse drive, alert levels, shield segments
    struct PowerTimer { int res; uint32_t due; int cb = 0; };   // cb: callback after activation (0x510fc0 EDX), 1 = begin cloaking 0x51e740
    std::vector<PowerTimer> power_timers;   // running activations (timer +0xa8, 0x4107d0 with callback 0x5116d0)
    int ls_kind = 0;             // life support timer +0x398 (0x51dcb0): message kind of the next stage 18…21, 0 = no timer
    uint32_t ls_due = 0;         // expiry of this timer (callback 0x51de90)
    bool crew_dead = false;      // crew death processed (0x51eea0)
    bool crew_dying = false;     // +0x1cc bit 31 (0x51dcb0 kind 21): the next ship tick processes the death of the crew (0x51ed80)
    bool tractor_snd = false;    // +0x1bc: sound handle "tbm" of the tractor beam (0x528040), on switching off "tbmoff" (0x528170)
    std::string warp_name;       // setwarpname: chosen warp destination
    int warp_planet = -1;        // setwarpname third argument: target body (warp destination+0x24 → ship+0x488, 0x540470); navigation −1 (0x4559ca)
    float warp_desired = 4.0f;   // desired warp factor (warp resource +0xb0): 4.0 on loading (0x517b62), navigation sets it (0x454f90 → 0x53f6f0)
    script::Script* fail_cb_script = nullptr;   // shipresourcefail (0x52b380): script ship+0x36c and procedure +0x370, 0 = none
    int fail_cb_proc = 0;
    bool friendly = false;       // shipsetfriendly (flag 0x200000): radar blue instead of red
    std::vector<int> probes;     // launched probes (list of the probe resource +0xb0, 0x51eb5d); deleted ones no longer count (0x526dd1)
    int probe_owner = -1;        // ship+0x100 (0x51eb72): owner of the probe; 0x52b7dc/0x52b7ea excludes the collision with it, 0x526dcb clears on deleting
    struct Objective { std::string id, text; bool visible = false; int state = 1; };   // shipaddobjective (list ship+0x4c0, 0x4048d0)
    std::vector<Objective> objectives;
    bool hidden = false;
    bool camera = false;
    bool deleted = false;
    double body_radius = 0;      // celestial body (findobj): radius from the .SYS
    bool identified = false;     // shipsetidentified (display of the name: not yet evaluated)        // deleteobject
    std::vector<int> hails;      // hail list (addhail/addstarfleethail)         // findobj("external camera"): camera without a model         // shipsethidden / loadship2 flag 0x400000 (ship+0x1cc, 0x52b680): invisible, not on the radar, cannot be targeted
    bool hail_list = false;      // res+0xb0 created: first addhail (0x5292c7), removehail only frees the slot (0x52947a)
    // resource state for scripts (shiprepairresource, damagesys, modifyresource, shipenableresource …): name in lower case → state 0..1 and switch
    struct Res { double health = 1.0; bool enabled = true, destroyed = false, repairing = false; double repair_ms = 0, repair_last = 0; };   // repair_ms: repair time (+0x7c; 0 = from the .SHP), repair_last: last repair step (+0x80)   // state +0x3c (0..1), switch (flag 1), destroyed (flag 0x400)
    std::map<std::string, Res> res;
    double repair_rate = 1.0;                // repair rate of the ship (ship+0x110, script name "Repair rate"); 0 = no repair
    double repair_rate_base = 1.0;           // normal value ship+0x108 (constructor 0x510745: 1.0; written nowhere else)
    bool repair_disabled_applied = false;    // unable to fight: rate drops to 0.1 (0x52b060)
    bool warp_final_set = false;             // setwarppositionoffset: end position of the next warp (ship+0x490…0x498)
    game::Vec3 warp_final{0, 0, 0};
    struct Named { std::string name; double p[3] = {0, 0, 0}; double mark[3] = {0, 0, 0}; bool has_mark = false; };
    std::vector<Named> subtargets;           // objsettarget: named areas of the object (Objmgr.c 0x46a910, list obj+0x78, 0x28 bytes per entry)
    struct SubTarget { int type = 0, idx = -1, owner = -1; };   // ship+0x440 (setter 0x5290e0): kind 1 resource (power.res), 2 system (power.systems), 3 named area (subtargets) of ships_[owner]; 0 = none
    int hidden_target = -1;                  // ship+0x43c: target hidden by the loss of target 0x51e000 (player ship only)
    SubTarget hidden_subtarget;              // ship+0x444: hidden sub target (0x51e09c)
    SubTarget subtarget;                     // original: pointer to resource/system or area index; a change of target does not delete it (only 0x514238 and the sensor flicker swap 0x51e09c write otherwise)
    int ai_aim = 0;                          // shipsetaim
    bool unscannable = false;                // shipsetunscannable
    struct Msg { std::string speaker, text, voice; };
    std::map<std::string, std::map<int, std::vector<Msg>>> res_msgs;   // shipsetdbaseindexmsg: resource → event kind → messages (Ship.c +0x9c)
    std::optional<Msg> death_msg, disabled_msg;   // shipsetdeathmsg / shipsetdisabledmsg (speaker, text, sound)
    bool alert_set = false;      // the level has been set at some time (original: without flag 0x20000/40000/80000 no level is chosen, resources according to the .SHP)
    int alert = 2;               // alert level: 0 red, 1 yellow, 2 green (flags 0x20000/0x40000/0x80000, graphic 0/1/2 after 0x52049b; actions 114/113/112)
    struct AnimClip { std::string trigger, lws_name, next; int dir = 1, frame_count = 1, frame_ms = 33; formats::Lws lws; };
    std::vector<AnimClip> anims; // animation:trigger:LWS[:next] (0x514aca, ship+0x3d4..+0x3e4)
    int anim_idx = -1, anim_dir = 0, anim_frame = 0;   // active clip, direction (+1/-1/0=pause), frame number
    uint32_t anim_accum_ms = 0;  // accumulated frame time (0x440740)
    std::vector<int> enemies;    // AI enemy list (controller +0x128): enemy/enemytokill/enemytodisable/notenemy/noenemies
    std::vector<int> disable_marks;   // enemy entries with entry bit +0x24 & 1 ("disable"): set by 0x4aa890, deleted by 0x4aa7d0
    bool immovable = false;      // Controller-Flag 0x100000
    // cloak ship+0x1cc: 2 cloaking in progress, 4 fully cloaked, 8 decloaking in progress, 0x10 fully decloaked (0x51e740, 0x51e8b0, 0x51e810, 0x51e900);
    // opacity of the ship node node+0xf8 (0x57d3c0/0x57d3d0), ±0.0125 per frame (0x51f3f9)
    uint32_t cloak = 0x10;   // constructor 0x510514: fully decloaked
    float cloak_alpha = 1.f;
    float time_uncloaked = 0, time_cloaked = 0;   // ship+0x430/+0x434 in s, per frame only with "Cloak" (0x51f465), start 0 (0x510692)
    bool cloaked() const { return (cloak & 6) != 0; }
    // shipAction "off" 0x4ac4ad: +0x40c = 0, node +0xc8..+0xd0 = 0; agent (+0x408) and controller target +0x54 stay; motion stays (desired v = v).
    // 0x57cee0 zeroes node +0x8c/+0x98 (turn step, 0x57cf40); set only by debris flight 0x52a340/0x5266xx and bodies 0x535xxx → without effect for ships
    void ai_off() { if (ai_action != "off") ai_off_prev = ai_action; ai_action = "off"; flight.accel = {0, 0, 0}; }
    int stay_cloak = 0;          // 1 stayCloaked (0x800), −1 stayUncloaked (0x1000), 0 none
    std::string ai_action;       // shipaction: z. B. "attack"
    std::string ai_off_prev;     // command before shipAction "off": off only sets +0x40c = 0 (0x4ac4bc), "on" +0x40c |= 3 (0x4abf3a) – the plan +0x408 keeps running
    bool tailgun_look = false;   // +0x1d0 bit 0: shipAction "tailgunner" (0x4305d0 → 0x52d530); the view keys 0x52d350 then switch tailgunner/off
    int ai_target = -1;          // controller target +0x54 (name +0x58), setter 0x4aa600 (e.g. follow 0x480ee5, 0x4aa600(0) in RWarpOut)
    // GoToPlan (0x482f70 → 0x49ecd0/0x49e860, ship+0x40c = 3): target taken as float, rule+0x2c = direction set last
    struct AiGoto { bool on = false; game::Vec3 target{0, 0, 0}, last_dir{0, 0, 0}; } ai_goto;
    // FollowPlan 0x49dac0/0x49d500 (shipaction "follow", 0x480eb0): node values on creation; d = max(500, 2·(R_target + R_own)),
    // r_own = R_own (+0x3b0), v1/v2 = top speed · 0.02 / 0.04
    struct AiFollow { bool on = false; int target = -1; double d = 0, r_own = 0, v1 = 0, v2 = 0; } ai_follow;
    // plan "Stop" 0x49c710 (shipaction "stop" 0x482180, FollowMonitorTarget): RSlowToStop + RUpdateShipCoords (mode 3); a = +0x300 · 0.5;
    // outputs stay as long as the ship does not move (start values (0,0,0) and (0,0,1) from the setup)
    // controller ship+0x408 (created once per ship 0x482750 → 0x4ac570, flags 0 there): +0x12c bit 0x2000 = no avoidance (caOff 0x480540),
    // bit 0x4000 = none of beams/torpedoes (ShotCAOff 0x481f10), both cleared by caOn 0x480570; +0x134 = ignored ship (caOffFor 0x4805b0, clearCAOffFor 0x4805d0)
    struct AvoidCtl { bool off = false, shots_off = false; int ignore = -1; bool exclusive_target = false; } avoid_ctl;   // exclusive_target: controller +0x12c bit 0x8000 (XTargetOn 0x4826c0 / XTargetOff 0x482690)
        struct AiStop { bool on = false; double a = 0; game::Vec3 pos{0, 0, 0}, dir{0, 0, 1};
                        int seq = 0; } ai_stop;
    // CoastThenStop (command 0x480670, plan 0x4a6550 with T = 3.0): rule status 4 = fresh, coast until (clock − start)·0.001 > T
    struct AiCoast { bool on = false, fresh = true, coasting = true; double t = 3.0; uint32_t start = 0; } ai_coast;   // seq: StopThenAIOff, status of the sequence RSequential (0 = none, 4 = fresh, 3 = running)
    // FlyInDirectionPlan (command 0x480af0, plan 0x48c290): direction normalised (0x478280), speed as double (plan+0x48/+0x60)
    struct AiFly { bool on = false; game::Vec3 dir{0, 0, 1}; double speed = 0; } ai_fly;
    // 0x51f760: history per ship update (+0x1e0/+0x1ec/+0x1f8 position, +0x204/+0x228/+0x24c rotation); three most recent positions, two rotations.
    // frame times +0x270/+0x274: start 50 ms (0x51e6fa), then the frame time; in the port the fixed tick (50 ms).
    game::Vec3 hist_pos[3]{}; game::Mat3 hist_rot[2]{};
    game::Mat3 oldest_rot{};     // +0x204: rotation belonging to hist_pos[0] for the warp afterimages
    game::PathPrediction path;   // path prediction 0x4a9c20 (controller +0x138…), after every movement step
    bool path_fresh = false;     // predicted in this tick; otherwise step_ai computes it at the end (the port does not move ships without a plan)
    // CameraFollowPlan (0x494880, command 0x482ba0): RCameraFollow 0x4e1370 → RUpdateShipCoordsX 0x4ca200 → 0x4c95e0 (camera set directly).
    // values of the camera "External Camera" (gdb M01): +0x2f4 = 120 (default 0x61aa0c), log 200 (0x432bff); +0x300 = 60; +0x2d0/+0x2d4 = 3/6.
    struct CamFollow { bool on = false; int target = -1; double radius = 200, cone = 0.31415926535897931; bool gap_logged = false; } cam_follow;
    float cam_max_speed = 120.f;
    game::FlightState flight;    // position (columns of the rotation matrix: rhs, up, forward), velocity, thrust
};

// ship list: in the original objects are fixed in memory (pointers stay valid while scripts load further ships).
// std::deque keeps references valid when appending; a std::vector moved and left held ShipInst& pointing into nothing.
using ShipList = std::deque<ShipInst>;

struct KeyBinding { script::Script* s = nullptr; uint32_t proc = 0; };

class Engine {
public:
    explicit Engine(std::string data_root);

    void start(const std::string& script_name);       // z. B. "main.int"
    void update(uint32_t now_ms);                      // advance scripts and timers
    formats::Rgba frame(bool replay = false) const;                       // current picture (RGBA, 640x480) including the cross fade
    // input: keyboard through InputEvent (SDL scancode, character, modifiers); keys become actions through the assignment (keys())
    void key_event(const InputEvent& in, bool down);
    void set_caps_lock(bool on) { caps_lock_ = on; }   // initial state from the system (0x55b26a)
    bool caps_lock() const { return caps_lock_; }
    void text_input(const std::string& utf8);       // typed text (for the console)
    void key(int code);                                // short form for tests: press a key (character guessed by US layout)
    void key_up(int code);
    std::string combat_report() const;   // debug: state of all ships
    void key_hold(int code);
    void mouse_move(int x, int y);
    void mouse_button(int x, int y, bool down, int button = 1);   // 1 lhs, 2 rhs
    void mouse_wheel(int notches);                                 // port addition: notches at the last mouse position, > 0 = upwards
    void joystick(const JoyState& j) { joy_ = j; }                 // state of joystick 1, evaluated in update (0x44d9e0)
    bool dialog_option_point(int index, int& x, int& y) const;   // click point of an option (centre of its hit area), for tests
    bool dialog_film_loading() const;                             // film of the node not yet loaded (for tools: skip only after that)

    // path of the scene file (.lws) for an animation field of the .SHP, like 0x43ec90 with the path resolution 0x440d90 (branch "scs")
    static std::string scene_file_path(const std::string& field);
    void force_system(const std::string& name) { forced_system_ = lower_name(name); }   // test aid: every moveto goes into this system
    void debug_enter_system(const std::string& system) { enter_system(player_, lower_name(system)); }   // tests: change of system of the player (0x536e60)
    void debug_move_player(const std::string& system) { if (player_ >= 0) { ships_[size_t(player_)].system = lower_name(system); place_system_bodies(ships_[size_t(player_)].system); place_default(ships_[size_t(player_)]); } }
    const std::vector<std::string>& log() const { return log_; }
    int logbook_camera() const { return logbook_.cam; }   // docaptainslog scene: index of the external camera, −1 = no scene
    const ShipList& ships() const { return ships_; }
    bool space_switch() const { return space_switch_; }   // [0x5cd770] (0x52d100)
    int handle_of(const ShipInst& sh) const;   // index of sh in ships_ (−1 if not contained)
    int player() const { return player_; }
    // sound: the engine decodes (formats::Pcm) and queues playbacks; the application mixes and plays them
    // pan: DirectSound stereo position −10000 (left) … 10000 (right) in 1/100 dB attenuation of the other side (0x530b50), only 3D sounds 0x411590
    struct SoundPlay { std::shared_ptr<const formats::Pcm> pcm; float volume = 1.f; std::string name; int pan = 0; bool loop = false; int ship = -1; };   // loop: repeat count 0xffff (0x5309b0); ship: shooter of a weapon sound
    std::vector<SoundPlay> take_sounds() { std::vector<SoundPlay> v; v.swap(sound_queue_); return v; }
    // new volume of running sounds of a channel (0x530ac0 on an existing handle); value as SoundPlay::volume
    std::vector<std::pair<std::string, float>> take_sound_volumes() { std::vector<std::pair<std::string, float>> v; v.swap(sound_volumes_); return v; }
    // sound channels halted since the last call: channel = part of the name before ":" (film, bridge, voice, slot0 … slot31, cloak<ship>, warp<ship>). The mixer discards
    // all running sounds of these channels. Query before take_sounds(), otherwise the cut would hit a new sound of the same channel.
    std::vector<std::string> take_sound_cuts() { std::vector<std::string> v; v.swap(sound_cuts_); return v; }
    uint32_t sound_cut_count(const std::string& channel) const { auto it = sound_cut_count_.find(channel); return it == sound_cut_count_.end() ? 0 : it->second; }
    uint32_t film_cuts() const { return sound_cut_count("film"); }      // film ended early (key/click, moviestop 0x450d10)
    uint32_t bridge_cuts() const { return sound_cut_count("bridge"); }  // bridge message replaced or ended (handle 0x603a20, 0x52b4a3)
    uint32_t voice_cuts() const { return sound_cut_count("voice"); }    // speech channel (channel 6, 0x53ec60)
    // music: next section (decoded) for the queue of the mixer; empty (pcm == nullptr) for silence. Volume from the options.
    SoundPlay music_next();
    bool music_enabled() const { return (opts_.flags & 0x1000) && (opts_.flags & 0x2000); }
    const MusicPlayer& music() const { return music_; }
    // music volume now (word [0x5c5d38], 0x453eb0 acts on the stream at once, 0x530ac0); lowered in the end credits while fading out
    float music_gain() const { return float(credits_vol_ >= 0 ? credits_vol_ : opts_.music_volume & 0xffff) / 32767.f; }
    bool play_sound(const std::string& name, float volume = 1.f);
    bool play_voice(const std::string& name);   // 0x409300: end the running speech sound (0x53ec60), then the new one on the speech channel
    void cut_speech();                          // 0x53ec60: end the speech sound (skip 0x409e10, new sound 0x409300)
    // speech sound through 0x53ecd0: with bit 4 of [0x5ba464] (SPEECH off) no sound, but occupied as long as the file (0x53ef81). Returns: file exists; busy_ms: occupation
    bool play_speech(const std::string& name, uint32_t& busy_ms, int prio = 0);   // prio: channel priority [0x5d07fc] during the sound
    bool speech_accepts(int prio) const { return prio == 0 || speech_over() || prio < speech_prio_; }   // 0x53ecde: smaller = more urgent, 0 = always
    std::string sound_path(const std::string& key) const;   // .acm file of a sound ("name.sfx": sounds/stereo/name.scm), empty if not found
    void say_message(script::Script* s, const std::string& speaker, std::string text, const std::string& voice);   // mmsaymessage
    void set_msg_timeout(int seconds) { msg_timeout_s_ = seconds; }
    void debug_set_player_pos(double x, double y, double z) { if (player_ >= 0) ships_[size_t(player_)].flight.pos = {x, y, z}; }
    const data::StarSystem* debug_system(const std::string& n) { return system(n); }
    double body_radius(const data::Body& b) { return body_model_radius(b); }   // for the radar zones of the remaster
    double debug_body_radius(const data::Body& b) { return body_model_radius(b); }
    bool debug_warp_running() const { return warp_running(); }   // tests: a warp sequence (up to setwarpcomplete) is running
    size_t queued_messages() const { return msg_queue_.size() + ship_msgs_.size(); }   // mmqmessage list and ship messages (0x6035d4)
    bool debug_speech_free() const { return speech_over(); }
    int debug_death_state() const { return death_state_; }   // [0x603c9c]
    size_t resource_message_count() const { size_t n = 0; for (const auto& r : res_msgs_) for (const auto& k : r.second) n += k.second.size(); return n; }   // table for ship 0
    void debug_resource_event(const std::string& name, int kind) { if (player_ >= 0) res_event(ships_[size_t(player_)], name, kind); }
    bool dialog_active() const { return dialog_.active; }
    // dialog loop 0x4079b0 (sayrun): on start halts all running sounds including the music stream (0x407a1b → 0x531230 → 0x530c90: remember
    // position, halt) and resumes them there at the end (0x407b50 → 0x531270 → 0x530d60). Sounds that begin in the dialog (film, speech) play.
    bool sounds_paused() const { return dialog_.active && dialog_.run && !dialog_.say; }   // name without suffix, searches sounds/ and sounds/{grs,dlg,drs}/
    // debug commands for scenarios: "near" puts the player ship 3000 units in front of the target (looking at the target)
    void debug_cmd(const std::string& c);
    void debug_area_damage(const game::Vec3& p, double r, int dmg, int no_shield) { area_damage(ships_[size_t(player_)].system, p, r, dmg, 0, 1.0, -1, no_shield, -1, game::WeaponKind::Photon, game::HitMode::Normal); }
    ShipInst* debug_ship(int i) { return i >= 0 && size_t(i) < ships_.size() ? &ships_[size_t(i)] : nullptr; }
    void debug_resource(int ship, const std::string& name, bool destroy);   // debug window: destroy or fully repair a resource in the power grid
    void debug_record_damage_notices(std::vector<std::array<int, 4>>* sink) { damage_notices_ = sink; }   // (victim, damage, kind, attacker)
    void debug_add_torpedo(int owner, const game::Vec3& pos, const game::Vec3& vel) { Torpedo t{pos, vel, owner, 1000.0}; torpedoes_.push_back(t); }
    size_t debug_torpedo_count() const { return torpedoes_.size(); }
    struct Debris { game::DebrisPiece piece; std::string system, tex_id; };   // flying debris (debris_)
    const std::vector<Debris>& debug_debris() const { return debris_; }
    const game::ParticleSystem& debug_particles() const { return particles_; }
    std::array<float, 3> ship_to_world(const ShipInst& s, const std::array<float, 3>& p) const;   // ship space → world (node +0xfc)
    size_t debug_warp_flash_count() const { return warp_flashes_.size(); }
    int debug_warp_flash_frame(size_t i) const { return i < warp_flashes_.size() ? warp_flashes_[i].frame : -1; }
    game::Vec3 debug_warp_flash_pos(size_t i) const { return warp_flashes_.at(i).pos; }
    const std::string& debug_warp_flash_system(size_t i) const { return warp_flashes_.at(i).system; }
    bool debug_ship_collision(int a, int b) { return ship_collision(a, b); }
    void debug_fire(bool photon) { if (player_ >= 0) { if (photon) fire_photon(player_); else fire_phasers(player_); } }
    size_t debug_ship_count() const { return ships_.size(); }
    int debug_text_width(int font, const std::string& s) const { return text_width(font, s); }
    int debug_target() const { return player_ >= 0 ? ships_[size_t(player_)].combat.target : -1; }   // target of the player ship (+0x438)
    size_t debug_tractor_beam_count() const { return tractor_beams_.size(); }
    bool debug_ai_aim_point(int a, int t, game::Vec3& out) { return ai_aim_point(a, t, out); }
    const game::PlanAgent* plan_agent(int ship) const;
    const game::TrackRecord* plan_track_of(int ship, int target) const;   // detection record of the agent for a target (read only)
    size_t debug_beam_count() const { return beams_.size(); }
    game::Vec3 debug_beam_start(size_t i) const { return beams_[i].start; }
    int debug_torpedo_inside(size_t i) const { return i < torpedoes_.size() ? torpedoes_[i].inside : -2; }
    int debug_torpedo_frame(size_t i) const { return i < torpedoes_.size() ? torpedoes_[i].frame : -1; }
    float debug_view_fov() const { return view_fov_; }
    int debug_radar_facing() const { return radar_facing_; }
    int debug_camera_mode() const { return camera_mode_; }   // tests: action 160, counter [0x5cd774]
    int debug_chase_mode() const { return chase_view_ ? chase_mode_ : 0; }   // tests: attached camera mode
    const game::Vec3& debug_chase_cam_pos() const { return chase_cam_.flight.pos; }
    game::Starfield& debug_starfield() { return starfield_; }   // tests: empty the star field when two pictures are to be equal (twinkle, dust)
    ShipInst* debug_player() { return player_ >= 0 && size_t(player_) < ships_.size() ? &ships_[size_t(player_)] : nullptr; }
    bool debug_request_alert(int level0) { return request_alert(player_, level0); }   // test aid: alert level as by key (0 red, 1 yellow, 2 green)
    bool debug_res_usable(const std::string& name) { return player_ >= 0 && res_usable(ships_[size_t(player_)], name); }
    // debug: call a procedure of a loaded script by name (invoke: runs at the next standstill)
    bool debug_call(const std::string& script, const std::string& proc) {
        for (size_t i = 0; i < host_.count(); ++i) {
            auto* sc = host_.at(i);
            if (lower_(sc->name) != lower_(script)) continue;
            const auto& pr = sc->file().procs;
            for (size_t k = 0; k < pr.size(); ++k) if (pr[k].start && pr[k].name == proc) { sc->invoke(uint32_t(k)); return true; }
        }
        return false;
    }
    static std::string lower_(std::string x) { for (auto& c : x) c = char(std::tolower((unsigned char)c)); return x; }
    // debug window (tab story script): scripts, timers and clock read only
    const script::ScriptHost& debug_script_host() const { return host_; }
    void debug_set_release_handlers(script::Script* s) {   // tests: all callbacks that the script release (0x429600) deletes
        warp_pre_ = warp_success_ = warp_complete_ = UseHandler{s, 0};
        disable_handlers_[-1] = death_handlers_[-1] = damage_handlers_[-1] = media_cb_ = Handler{s, 0};
        keys_[int('a')] = KeyBinding{s, 1};
    }
    void debug_set_key(int key, script::Script* s, uint32_t proc) { (key < 0 ? default_key_ : keys_[key]) = KeyBinding{s, proc}; }   // Tests
    int debug_release_handlers() const {
        return (warp_pre_.s != nullptr) + (warp_success_.s != nullptr) + (warp_complete_.s != nullptr) + int(disable_handlers_.count(-1))
             + int(death_handlers_.count(-1)) + int(damage_handlers_.count(-1)) + (media_cb_.s != nullptr) + (keys_[int('a')].s != nullptr);
    }
    struct DebugTimer { uint32_t due; const script::Script* s; uint32_t proc; };
    std::vector<DebugTimer> debug_timers() const { std::vector<DebugTimer> v; for (const auto& t : timers_) v.push_back({t.due, t.s, t.proc}); return v; }
    // tab "mission": all registered script callbacks and the billboard lines (implemented in debug_view.cpp)
    struct DebugHandler { std::string kind, key; const script::Script* s; int proc; };
    std::vector<DebugHandler> debug_handlers() const;
    struct DebugBillboard { std::string name, text; int color; };
    std::vector<DebugBillboard> debug_billboards() const;
    uint32_t debug_now() const { return now_; }
    std::string describe_triggers() { std::string o; for (size_t i = 0; i < host_.count(); ++i) o += host_.at(i)->describe_triggers(); return o; }
    std::string current_window;

    // controls and console
    KeyBindings& keys() { return bindings_; }
    void trigger_action(int id);                               // trigger an action of the original (its number)
    bool console_open() const { return console_; }
    bool quit_requested() const { return quit_; }
    bool debug_help_page() const { return help_page_; }
    // directory of the saved games (empty = saving and loading off; tests thus write nothing to disk)
    // after replaying, the already loaded options and keys apply.
    void resume_save_dir(const std::string& dir) { save_dir_ = dir; }
    void set_save_dir(const std::string& dir) { save_dir_ = dir; load_options(); load_keys(); }
    int language() const { return language_; }                // 0..4 as "efgis" (language.hpp)
    std::string debug_sdb_text(const std::string& table, int id) { return strings(table).get(size_t(id)); }   // for tests
    void set_language(int lang);                               // reload string tables, keyboard layout as 0x55b4e0
    // save/restore the export variables of the scripts (opcodes saveexports/read); false on a file error or without a directory
    bool save_exports(int slot);
    bool load_exports(int slot);
    void set_export(const std::string& name, int value) { host_.extvars[name] = script::Cell::integer(value); }
    int export_value(const std::string& name) const { const auto it = host_.extvars.find(name); return it == host_.extvars.end() ? 0 : int(it->second.v); }
    bool menu_active() const { return bool(menu_); }
    void console_command(const std::string& line);     // execute a command (output goes into the log)
    void set_log_file(const std::string& path, const std::string& note = "");   // log additionally into a file (appended, written at once); header line with time, program version, note
    void log_line(const std::string& text);               // line into the log (console + file)

    // ---- Read access for the remaster ---------------------------------------------------------------
    // Read only: const, no change of state, no logic. The remaster keeps calling frame() in every tick (it advances
    // HUD, star field and the script random) and draws the space view from describe_scene itself.
    // scene without rasterising: models, lights, images (explosions, torpedoes, warp flashes, lens flares, lead markers), particles
    // (projected onto cam.width × cam.height). render_scene_into rasterises exactly this description.
    struct SceneDesc {
        std::vector<render::SceneModel> models;
        render::SceneLight light;
        std::vector<render::SceneSprite> sprites;
        std::vector<render::ScenePixel> particles;
        struct Body { size_t model; std::string name; int texture; bool sun; };
        std::vector<Body> bodies;          // which of the models are planets, moons and suns (data::Body)
        std::deque<formats::Lwo> meshes;   // meshes that models point to (phaser and tractor beams)
    };
    SceneDesc describe_scene(const render::Camera& cam, const ShipInst& sh, bool include_own, const ShipInst* cam_parent = nullptr,
                             bool draw_reticles = false) const;
    struct RemasterView {
        bool space_view = false;          // flight view (from simstart)
        bool menu_in_flight = false;      // menu from flight (main.gfx instead of cockpit)
        bool dialog_active = false;       // dialog or message window open
        bool chase_view = false;          // outside view (action 160)
        int chase_mode = 5;
        int chase_steps = 0;              // ticks of the external camera (0 = desired point not yet approached)
        game::FlightState chase_cam;      // position and rotation of the external camera
        int logbook_cam = -1, logbook_ship = -1;   // docaptainslog: view from the external camera onto the ship
        int warp_cam = -1;                // warp of the player: view from the external camera
        uint32_t warp_turn_ms = 0;        // with it: duration of the turn before the jump
        bool warp_away = false;           // with it: the ship jumps or is gone
        bool player_is_camera = false;    // view = camera (0x525680)
        bool sensor_noise = false;        // nebula that disturbs the sensors [0x5cd770]
        uint16_t space_rgb5 = 0;          // space colour (nebula), 0 = black
        const game::Starfield* starfield = nullptr;
        std::vector<std::string> info_lines;   // info lines at the top (History.c)
        uint32_t now_ms = 0;              // engine clock
        struct Beam { int owner = -1, bank = -1; std::string system; game::Vec3 start{}, tip{}, dir{}; double len = 0, age = 0; bool hit = false; std::array<uint8_t, 3> color{}; };   // phaser beams (beams_)
        struct Torpedo { int owner = -1; game::Vec3 pos{}, vel{}; double born_ms = 0; bool plasma = false; std::array<int, 3> color5{}; };   // torpedoes (torpedoes_)
        struct WarpFlash { game::Vec3 pos{}; std::string system; float age = 0; bool arrival = false; };   // warp flashes (warp_flashes_): seconds since the start; arrival = a ship comes out of warp
        std::vector<WarpFlash> warp_flashes;
        struct Blast { game::Vec3 pos{}; float radius = 0, age = 0, seconds = 0; int type = 0; uint64_t id = 0; };   // explosions (hit_lights_): half picture width, age 0–1, duration, game::ExplosionType
        std::vector<Beam> beams;
        // phaser shots of the recent past (shots_), also after the beam has hit: from = exit point on the ship now, tip = tip or
        // hit point on the hit ship now, along = direction of the shot as it has turned with the shooter, hit_ms < 0 = not hit
        struct Shot { int owner = -1; std::string system; game::Vec3 from{}, tip{}, along{}; double born_ms = 0, hit_ms = -1; std::array<uint8_t, 3> color{}; uint64_t id = 0;
                      int hit_ship = -1; bool burns = false; std::array<float, 3> hit{}, into{}; };   // burns = hull hit (not shield, not disabling); hit point and direction in the space of the ship
        std::vector<Shot> shots;
        std::vector<Torpedo> torpedoes;
        std::vector<Blast> blasts;
        bool lens_flare = true;           // game setting lens flares; off in the nebula (space colour) as in the original
        std::set<int> at_warp;            // ships whose warp sequence is running
    };
    RemasterView remaster_view() const;
    // film or full screen of the dialog that is currently on screen (name in lower case, e.g. "m05cl001", "fed"); empty = none
    std::string shown_picture() const;
    // flight on screen (cockpit, station, dialog picture or menu from flight): alert level of the own ship 0 red, 1 yellow, 2 green or not set; otherwise −1
    int bridge_alert() const;
    int bridge_screen() const;     // overlay 1 to 6 as debug_open_station, 7 navigation; otherwise 0 = Starfleet bridge (sim.sdf), 8 = other screen, 9 = menu from flight
    uint32_t clock_ms() const { return now_; }
    // alternative 3D display: frame() does not rasterise the scene but leaves its area transparent (alpha 0) and remembers what it
    // is to be drawn with. Everything on top (cockpit, displays, target frame, dialogs, pointer) stays, as do random and star field. Display only.
    // widescreen: views without a bridge (full screen HUD, external cameras) become wide_ × 480, the displays move to the edges. They then lie
    // together with the target frame in overlay, the picture of frame() keeps only dialogs, info lines and pointer.
    struct ExternalScene {
        bool active = false;              // the last picture had a 3D area
        int x = 0, y = 0;                 // position in the picture (640 or wide × 480), size = cam.width × cam.height
        render::Camera cam;
        const ShipInst* focus = nullptr;  // arguments for describe_scene; valid until the next update()
        const ShipInst* parent = nullptr;
        bool include_own = true, reticles = false;
        struct Galaxy { const formats::Lwo* mesh; const formats::Indexed* tex; render::Vec3 pos; render::Mat3 rot; std::string folder; };
        std::vector<Galaxy> galaxies;     // star type 4
        render::DustViewer dust;          // ship, warp, direction and speed for the dust
        bool wide = false;
        formats::Rgba overlay;            // only wide: displays onto wide × 480
    };
    void set_external_scene(bool on, int wide = 640) { external_on_ = on; external_wide_ = wide; external_ = {}; }
    const ExternalScene& external_scene() const { return external_; }
    // camera of the full screen HUD for the next frame(), only in the alternative display in widescreen (chase_view.hpp); empty = inside the ship
    void set_external_view(std::optional<ExternalView> view) { external_view_ = std::move(view); }
    std::pair<game::Vec3, game::Mat3> cockpit_axes() const;   // position and rotation of the cockpit camera including the view direction (left, back, right)
    static constexpr int kMouseFire = 4;   // for button of mouse_button: the click may fire in the full screen HUD
    int take_bench_request() { return std::exchange(bench_request_, 0); }   // console "bench": performance measurement in seconds, 0 = none
    struct ShotRequest { std::string name; double second = -1; };
    std::optional<ShotRequest> take_shot_request() { return std::exchange(shot_request_, std::nullopt); }   // console "shot": camera move of the remaster
    bool warp_shots() const;                                  // console "shot warp on|off": camera of the remaster during the warp of the player
    bool movie_mode() const { return movie_mode_; }
    bool god() const { return god_; }                         // console "god": the player ship takes no damage
    // zones on the radar in which something is possible, only in the alternative display (camera moves of the remaster)
    struct RadarZone { game::Vec3 pos{}; double radius = 0; bool inside = false; };
    void set_radar_zones(std::vector<RadarZone> zones) { radar_zones_ = std::move(zones); }
    bool take_fps_request() { return std::exchange(fps_request_, false); }   // console "fps": switch the frame rate in the window on or off
    bool bridge_active() const;                               // the same on the bridge
    void enter_hud();                                         // from there into the full screen HUD, as through the main viewer; the stored choice of action 24 stays
    bool hud_active() const;                                  // flight in the full screen HUD, keys go to the ship
    bool pointer_idle() const;                                // space picture without use for the mouse pointer: full screen HUD away from its edges, outside, chase and film cameras
    bool key_unused(const InputEvent& e) const;               // no action and no script key on this key
    bool bench_sync() const { return bench_sync_; }          // "bench … gpu": wait for the graphics card after every section
    double chase_tuning(const std::string& name) const;       // setting from kChaseTuning
    int target_ring() const;                                  // console "ring": 0 no lock rings, 1 they fade after the lock, 2 they stay
    void save_display_value(const std::string& key, std::pair<int, int> v);   // like a DisplayOption, but without a line in the menu
    void set_wide_pointer(int x) { wide_pointer_x_ = x; }   // pointer position on the wide area (mouse_move only knows 0–639)
    // alternative font display: frame() does not draw texts made only of characters in chars but puts them into external_text(wide)
    // (position, width, wrapping and colour as in the original). Empty set = off. images: display graphics (file names in lower case, TextRun::kRing) that are
    // likewise only stored.
    void set_external_text(const std::bitset<256>& chars, std::set<std::string> images = {}) { external_chars_ = chars; external_images_ = std::move(images); text_[0] = text_[1] = {}; }
    // settings of the alternative display (menu 21, DisplayOption); empty list = no page. saved_display_option: state from options.cfg
    // (choice, strength). Written when leaving the page.
    void set_display_options(std::vector<DisplayOption> options);
    const std::vector<DisplayOption>& display_options() const { return display_options_; }
    // assignment page of the alternative display (menu 22, DisplayItem): entries and hint lines (UTF-8, up to three). The player changes the choice
    // in display_items(); the display has to save it. display_item_model: ship of the chosen entry for the preview in kItemPreview
    struct ShipType { std::string id, name, ship_class; };   // folder (lower case), load name, class
    std::vector<ShipType> ship_types();
    void set_display_items(std::vector<DisplayItem> items, std::vector<std::string> notes);
    const std::vector<DisplayItem>& display_items() const { return display_items_; }
    const DisplayItem* display_item() const { return menu_ ? menu_->display_item() : nullptr; }   // chosen entry as long as the page is open
    std::optional<render::SceneModel> display_item_model() const;
    // turning ship of the page VIDEO (with stars), the library and the communications station, or the planet of the latter two, in the picture of the last frame(); with set_external_scene the
    // engine leaves its field black. Valid until the next update()
    struct ShipPreview {
        struct Dot { int x = 0, y = 0; formats::Rgb color{}; };   // points from the top left corner of the field
        std::string id;          // folder of the ship (lower case)
        render::SceneModel model;
        render::Mat3 rot{};      // camera, looking at the origin
        int x = 0, y = 0, w = 0, h = 0;   // field on 640 x 480
        std::vector<Dot> dots;
        std::string planet;      // planet instead of a ship: body_key or, in the library, the topic
        int texture = 0;         // its original picture PLTXT<n>
        int picture = 0;         // library: number of the picture LIB<nn>PLT instead
    };
    std::string body_key(const std::string& system, const data::Body& b) const;   // system/name#place in SceneDesc::bodies: names occur several times
    const std::optional<ShipPreview>& ship_preview() const { return ship_preview_; }
    // display only: ship model as it was loaded (level of detail 0, without damage), and the textures of its class
    formats::Lwo undamaged_model(const ShipInst& s) const;
    render::TextureLookup ship_textures(const ShipInst& s) const;
    // port addition, off by default: phaser points with a firing arc of their own per ship directory (lower case). Only for the own ship and not in the net game:
    // if the target is within the arc of a point, at most mount_limit degrees (console "sidebanks") beside the bow, the next loaded
    // bank fires from there. Charge, damage and number of banks stay those of the ship. Part of the game state (mission state, event "S").
    void set_phaser_mounts(std::map<std::string, game::MountSet> mounts) { phaser_mounts_ = std::move(mounts); ++phaser_mounts_revision_; }
    const std::map<std::string, game::MountSet>& phaser_mounts() const { return phaser_mounts_; }
    int phaser_mounts_revision() const { return phaser_mounts_revision_; }
    // port addition, off by default: space station (directory FSTA) at its true height, scale of the Enterprise; not in the net game. Stations already loaded change
    // at once, ships that would be inside the hull move out of it.
    // script distances to the station then count from its hull (ShipInst::grown). Part of the game state (mission state, event "G").
    void set_true_station_size(bool on);
    bool true_station_size() const { return true_station_size_; }
    int text_language() const { return port_language(); }    // language of the texts of the port
    std::optional<std::pair<int, int>> saved_display_option(const std::string& key) const {
        const auto it = display_saved_.find(key);
        return it == display_saved_.end() ? std::nullopt : std::optional(it->second);
    }
    // pointer of this picture if images contains "pointers/<name>" (otherwise frame() draws it): name without suffix, frame of the sequence, hotspot
    struct ExternalPointer { bool visible = false, wide = false; std::string name; int frame = 0, x = 0, y = 0; };
    const ExternalPointer& external_pointer() const { return external_pointer_; }
    // additional areas of the alternative display above the regions of the game, on the Starfleet bridge (sim.sdf) or in the full screen HUD: own pointer
    // "pointers/<name>", a click selects the screen target (empty: stays) and is reported once with the number id
    struct ExtraRegion { int id = 0; bool hud = false; std::vector<std::pair<int, int>> pts; std::string pointer; int frame = 0; std::string target; };
    void set_extra_regions(std::vector<ExtraRegion> r) { extra_regions_ = std::move(r); }
    int take_extra_click() { return std::exchange(extra_click_, 0); }   // 0 = none
    const TextLayer& external_text(bool wide) const { return text_[wide]; }   // relative to the picture of frame() or to external_scene().overlay
    // start of a mission (log scene docaptainslog after briefing and loading screen): name according to the mission list (Windows-1252) in the chosen language,
    // time since the start of the scene; empty = no scene or aborted. loading: world loaded but no view
    // opened yet (view_pending, one picture before the scene)
    struct MissionTitle { std::string text; uint32_t ms = 0; bool loading = false; };
    MissionTitle mission_title() const;
    // colour fade, brightness and gamma of the picture as a gradient (64 × 1, input = grey value i · 255/63)
    formats::Rgba display_ramp() const;

private:
    friend struct EngineOps;
    bool external_on_ = false;
    int external_wide_ = 640;
    std::optional<ExternalView> external_view_;
    std::bitset<256> external_chars_;
    std::set<std::string> external_images_;
    mutable ExternalPointer external_pointer_;
    std::vector<ExtraRegion> extra_regions_;
    int extra_click_ = 0;
    const ExtraRegion* extra_region_at(int x, int y) const;
    std::vector<DisplayOption> display_options_;
    std::vector<DisplayItem> display_items_;
    std::vector<std::string> display_notes_;
    std::string item_ship_name_;
    std::unique_ptr<ShipInst> item_ship_;
    void item_preview_frame();
    render::TextureLookup preview_textures(const std::string& id) const;
    mutable std::optional<ShipPreview> ship_preview_;
    bool note_ship_preview(formats::Rgba& img, const ShipInst& s, const render::Mat3& rot, int x, int y, int w, int h) const;   // false: the engine draws the ship itself
    bool note_planet_preview(formats::Rgba& img, const std::string& key, int texture, int picture, int x, int y, int w, int h) const;   // likewise the original picture
    bool note_globe(formats::Rgba& img, const ShipInst& object, const data::Body& b, formats::Rgb c, double radius, double cx, double cy, TextRun::Clip clip) const;
    std::map<std::string, std::pair<int, int>> display_saved_;
    void display_options_write();
    // language choice of the page: applies to the texts of the port, to the whole game only if its string table exists in this language
    void apply_display_language();
    int port_language() const { return display_language_ >= 0 ? display_language_ : language_; }
    int display_language_ = -1, auto_language_ = 0;   // −1 = automatic; language before the choice
    std::string fb_picture_;   // full screen picture shown last with show_gfx
    mutable TextLayer text_[2];
    bool note_text(formats::Rgba& img, int id, int x, int y, const std::string& s, formats::Rgb c, int clip = 640) const;   // clip: visible width; false: draw as pixel font
    bool note_image(formats::Rgba& img, const std::string& name, const formats::Rgba* pixels, int x, int y, int w, int h, TextRun::Clip clip, formats::Rgb c = {}, double phase = 0) const;   // false: draw as pixel image
    // section (sx, sy, w × h) of a picture at (dx, dy): blit_rgba or, if the alternative display knows the name, only name and position
    void blit_named(formats::Rgba& img, const std::string& name, const formats::Rgba* pic, int sx, int sy, int w, int h, int dx, int dy, double phase = 0) const;
    void blit_widget(formats::Rgba& img, const std::string& name, int w, int h, int x, int y, bool opaque = false) const;   // flc_widget
    // part of a console (button cell, bar): only reported to the alternative display under name, without covering the console below; otherwise blit_rgba
    void blit_part(formats::Rgba& img, const std::string& name, const formats::Rgba* pic, int sx, int sy, int w, int h, int dx, int dy, double phase = 0) const;
    void finish_text(TextLayer& layer, formats::Rgba& img, size_t first, bool levels) const;
    int wide_pointer_x_ = -1;   // −1: no mouse movement yet, then from mx_
    int external_width() const;                  // picture width of a view without a bridge: 640 or external_wide_
    formats::Rgba external_canvas(int w) const;  // area in the key colour
    formats::Rgba external_finish(formats::Rgba img) const;   // wide picture to overlay, an empty 640×480 area remains
    mutable ExternalScene external_;
    struct TargetClock { int target = -1; uint32_t picked = 0, last = 0; bool out = false; size_t main = 0; TextRun::Target shown = {};
                         struct Ring { double held = 0, gone = 0; } ring[2] = {}; ShipInst::SubTarget sub = {}; };   // target marking in the alternative display, display only
    mutable TargetClock target_clock_;
    void note_external(render::Camera cam, int x, int y, const ShipInst& focus, bool include_own, const ShipInst* parent, bool reticles) const;
    render::DustViewer dust_viewer() const;
    const formats::Indexed* galaxy_texture(const std::string& galaxy, const formats::Lwo& mesh) const;
    static void key_to_alpha(formats::Rgba& o);
    void apply_levels(formats::Rgba& o) const;   // fades and gamma onto the finished picture
    struct Timer { uint32_t due; script::Script* s; uint32_t proc; };

    std::string root_;
    std::map<std::string, std::string> files_;        // path in lower case relative to root_ -> real path
    // expansion "Chekov's Lost Missions" (index_expansion)
    std::map<std::string, std::string> expansion_files_, base_files_;   // files only for its missions; files_ without them
    bool expansion_on_ = false;
    void index_expansion();
    void use_expansion(bool on);
    std::string mission_list(const std::string& file) const;   // lines "script.int:name", with the missions of the expansion
    static bool is_expansion_mission(int num) { return num == 3 || num == 4 || num == 10 || num == 11 || num == 24 || num == 25 || num == 27; }
    script::ScriptHost host_;
    uint32_t now_ = 0;

    // display
    std::vector<uint8_t> fb_;                           // 640x480 indexed
    formats::Palette pal_{};
    formats::Palette loading_pal_{};   // palette when the loading bar is created: in the original the loading screen is already on screen in RGB, color.pal before simstart does not recolour it
    std::vector<uint8_t> pal_tables_;                    // tables of the .PAL (0 = RGB555 -> index)
    std::array<uint8_t, 256> pal_valid_{};               // 0x6436d0: palette entry valid
    // palette stack 0x54fec0 (push) / 0x54ff40 (pop): the first dialog film pushes and loads movies.pal (0x409246/0x409253, 0x409269),
    // the end of the dialog restores it (0x407b0b/0x407a96, flag [0x5ba424])
    struct PalState { formats::Palette pal; std::vector<uint8_t> tables; std::array<uint8_t, 256> valid; };   // 0x54fec0 also saves 0x6436d0
    std::vector<PalState> pal_stack_;
    bool film_pal_ = false;
    bool station_pal_ = false;   // a station has pushed the palette (0x54fec0) and set a colour system of its own
    void station_palette_push(const char* background, std::initializer_list<int> keep_idx);
    void station_palette_pop();
    void eng_set_view(bool dc);
    std::string film_missing_;                // missing film reported last (one log line per film)
    std::map<std::string, Window> windows_;
    float fade_from_ = 1, fade_to_ = 1;
    uint32_t fade_start_ = 0, fade_len_ = 0;
    float brightness(uint32_t t) const;
    // colour fade fadetocolor/fadefromcolor (0x41f640/0x41f7e0 → 0x424160): palette of 256 equal entries ftol(fraction · 31) (6 bit),
    // linear between picture and colour per channel: source + (target − source) · t / duration (integer); after fadetocolor the colour stays
    struct ColorFade { int r = 0, g = 0, b = 0; bool to_color = false; uint32_t start = 0, len = 0; };
    std::optional<ColorFade> color_fade_;

    // input
    std::vector<Region> regions_;
    KeyBinding keys_[256];
    KeyBinding default_key_;
    std::vector<Timer> timers_;
    int mx_ = 0, my_ = 0;
    bool mouse_seen_ = false;                                 // draw the pointer only once the mouse has reported

    // world
    ShipList ships_;
    int player_ = -1;
    bool sim_running_ = false;   // [0x5c3ec8]: simulation running (set by simstart 0x4433b0, cleared by simstop 0x4432e0)
    void sim_start();            // 0x443600 → 0x4433b0 → 0x526b40
    void sim_stop();             // 0x443650 → 0x4432e0 → 0x5279a0
    int death_state_ = 0;   // [0x603c9c]: 1 = player ship destroyed (0x5260d0 → 0x526133 edx = 1 → 0x526960, 0x526a7e), 2 = death of a ship's crew (0x51eea0); read by 0x52d120
    std::string forced_system_;
    bool space_view_ = false;                                 // flight view (from simstart)
    bool view_open_ = false;                                  // a view has been opened since simstart (0x525680 → 0x4431b0: [0x5c3e60] ≠ −1)
    // before that the picture body does not draw (0x444f6e), the loading screen stays (gdb M01 2026-12-28: 0x444fd0 never runs up to docaptainslog)
    bool view_pending() const { return space_view_ && !view_open_ && player_is_camera(); }
    bool help_page_ = false;                                  // help page (action 34 → 0x4375d0 → 0x46dca0), modal until ESC or PREVIOUS
    bool menu_in_flight_ = false;                             // menu from flight (space branch 0x44bf64): main.gfx instead of cockpit, palette on the stack
    std::map<std::string, data::StarSystem> systems_;
    const data::StarSystem* system(const std::string& name);
    void place_system_bodies(const std::string& name);   // 0x535c30: bodies onto the orbit position at the stardate (on loading/entering)
    formats::Rgba render_space(bool replay = false) const;
    formats::Rgba render_camera_view(const ShipInst& camship, const ShipInst& focus, bool replay = false) const;   // log scene: view from the external camera                       // outside view (chase camera) – development view
    // cam_parent: ship the camera is attached to (bridge: camera node below the ship, 0x52d350); otherwise the camera stands alone
    void render_scene_into(formats::Rgba& img, const render::Camera& cam, const ShipInst& sh, bool include_own, render::TileUpdate* tiles = nullptr,
                           std::vector<float>* depth = nullptr, const ShipInst* cam_parent = nullptr, bool draw_reticles = false) const;
    // 3D area of the cockpit view standing as in the original: two frame buffers alternating (gdb 2026-11-29: buffers 0x26b0020/0x2760020 per frame),
    // tile counter shared (render::TileUpdate). Created anew as soon as position or size of the area change.
    struct CockpitView { formats::Rgba buffers[2]; render::TileUpdate tiles; int x = 0, y = 0, w = 0, h = 0, next = 0; uint16_t bg_rgb5 = 0; bool external = false; };
    mutable CockpitView cockpit_view_;
    formats::Rgb fog_color() const;     // colour of the palette index of the space colour (0x5773a0)
    render::SceneLight::Fog space_fog() const;   // nebula of the view (0x538080), off without a space colour
    formats::Rgb space_color() const;   // the same as background of the 3D area
    void nebula_noise(const ShipInst& sh, int w, int h, formats::Rgba* img) const;   // 0x4450f7 → 0x50fb30/0x5100f0
    // direction of the space light set last [0x5f9f14]; empty = initial position from 0x4435a0. simstop removes the light (0x443340). mutable: the setter is the picture (0x440670).
    mutable std::optional<game::Vec3> space_light_dir_;
    mutable float nebula_drift_ = 0.f, nebula_step_ = 0.0024999999f;                 // [0x5f9e8c], [0x5c3ec4]
    // replaying (frame(true)): one standing 640×480 area instead of creating and filling 1.2 MB per frame; its content is never shown
    mutable formats::Rgba replay_canvas_;
    formats::Rgba take_replay_canvas() const;
    void draw_crosshair(formats::Rgba& view, const ShipInst& sh, const data::ScreenDef& sd) const;   // into the standing area, noting in the overlay
    formats::Rgba render_cockpit(bool replay = false) const;                     // cockpit view (Mainview or FullView) with displays according to SCREENS/*.SDF
    void draw_widgets(formats::Rgba& img, const data::ScreenDef& sd, const ShipInst& sh, int player, bool replay) const;   // hud.cpp
    void draw_target_texts(HudPane& pane, const ShipInst& s, int mask, double distance) const;   // hud.cpp
    void draw_damage_diagram(HudPane& pane, const ShipInst& s, int mask, bool is_target, double distance) const;
    std::optional<double> sensor_glitch_strength(const ShipInst& sh) const;   // 0x520230/0x5202f5: nullopt without effect (off and no change of space)
    int target_quality_for(const ShipInst& viewer, const ShipInst& target) const;   // 0x51e270
    void apply_radar_noise(formats::Rgba& buf, double strength) const;        // 0x50fb30 (mask 7, period 1000 ms)
    double section_health(const ShipInst& s, const std::string& names) const;   // 0x521e40
    const formats::Indexed* mask_image(const std::string& rel_no_ext) const;   // PCX mask from a path without suffix (e.g. gfx/rdr01ast)
    const formats::Indexed* rad_image(const std::string& file) const;   // <name>.rad → ships/<prefix>/damage/<name>.pcx (0x442da9)
    mutable std::map<std::string, formats::Indexed> rad_cache_;
    const formats::Rgba* anim_frame(const std::string& name, uint32_t t_ms, bool opaque = false) const;   // frame of an FLC file (ANIMS/) at time t, colour 0 transparent (opaque: covering)
    double anim_phase(const std::string& name, uint32_t t_ms) const;   // position in the run for it, 0 to 1 (for reported graphics)
    // bridge crew (SDF "bridgeanim"/"addbridgeanim", film sprites MOVIES/<clip>.MVE with mask .MRA): per group a random clip, then the next one (FUN_0051fc40/0051fd90)
    struct CrewClip { double frame_ms = 100; std::vector<formats::Rgba> frames; };
    struct CrewState { int clip = -1; double start_ms = 0; };
    mutable std::map<std::string, CrewClip> crew_clips_;
    mutable std::map<std::string, CrewState> crew_state_;
    mutable uint32_t crew_rng_ = 12345;
    const CrewClip* crew_clip(const std::string& name) const;
    void draw_crew(formats::Rgba& img, const data::ScreenDef& sd, bool replay) const;
    // FLC widget with its own clock (0x4121d0 → 0x412510): on the first draw last time = now − interval − 1; per draw, from
    // last + interval ≤ now, (now − last) / interval frames further (at most 4), last := now. flc_widgets_reset on opening.
    const formats::Rgba* flc_widget(const std::string& name, bool opaque = false, bool once = false) const;
    void flc_widgets_reset() { flc_clocks_.clear(); shield_rise_.erase(-1); }
    // alternative display only: raising and lowering of the shields in a display (key: ship, −1 tactical station), Plan::raised and Plan::lit.
    // on the first picture of a display they are already up (replay: build-up from the start). level: last strengths while up
    struct ShieldRise { uint32_t raised = 0, seen = 0; float lit = 0; std::array<float, 6> level = {}; };
    ShieldRise& shields_raised(int key, bool up, bool replay = false) const;
    mutable std::map<int, ShieldRise> shield_rise_;
    struct FlcClock { int frame = -1; int64_t last = 0; };
    mutable std::map<std::string, FlcClock> flc_clocks_;
    mutable std::map<std::string, std::pair<int, std::vector<formats::Rgba>>> anim_cache_;   // name -> (frame interval ms, frames)
    mutable std::map<std::string, std::vector<formats::Indexed>> anim_indexed_;   // the same frames indexed with their palette (for flc_widget)
    mutable std::map<std::string, formats::Rgba> flc_remapped_;                     // converted widget images, valid for flc_remap_gen_
    mutable int flc_remap_gen_ = -1;
    mutable int menu_flc_page_ = -1;   // menu page drawn last: new page → widgets anew (build-up per page, 0x50aff0)
    bool chase_view_ = false;                                 // outside view (camera mode != 0)
    // 0x5241e0 → 0x52d1b0(0, 0): station, navigation, archive, flight menu, help and film set the camera mode to 0 and the external camera to
    // "off"; at the end 0x525690/0x525680 attaches the view to the player ship again (cockpit)
    void leave_outside_view() { if (player_ >= 0) { camera_mode_ = 0; chase_view_ = false; } }   // never reached without a player ship (0x4091a3, 0x4094f9)
    int camera_mode_ = 0;                                     // action 160: camera mode [0x5cd774] 0–5 (0x52d180)
    int chase_mode_ = 5;                                      // outside mode 1–5 attached last (offset in render_space)
    struct ChaseCam { game::FlightState flight; game::Vec3 hist[3]{}; int steps = 0; } chase_cam_;   // external camera [0x61a9f8]: history +0x1e0…, plan+0x2c
    void step_chase_cam();
    std::string screen_;                                      // chosen screen of the bridge (name from the .SHP, empty = SelectScreen); action 24 and regions change it
    std::string active_screen() const;                        // name of the screen in lower case
    bool full_view() const { return active_screen() == "fullview"; }
    const data::ScreenDef* active_screen_def() const;         // SDF of the active screen of the player ship
    // mouse (mouse.cpp): pointer shapes from POINTERS/*.MDF, screen regions from the SDF lines "region" (events as FUN_0050ac60)
    struct PointerFrame { formats::Indexed src; formats::Rgba img; int hx = 0, hy = 0; };   // src: file, img: with its own palette
    struct PointerSet { std::vector<PointerFrame> frames; bool animated = false; };
    const PointerSet* pointer_set(const std::string& mdf) const;
    void set_pointer(const std::string& mdf, int frame);
    bool set_pointer_shape(const std::string& file, int hx, int hy);   // mouseshape (0x427ab0 → 0x44ff00)
    void draw_pointer(formats::Rgba& img, int x) const;   // x: pointer position (mx_, in widescreen wide_pointer_x_)
    void screen_mouse_move(int x, int y);
    void screen_mouse_button(bool down);
    void region_event(size_t index, int event);               // 1 click (release), 2 enter, 3 leave
    void select_screen(const std::string& name);
    mutable std::map<std::string, PointerSet> pointer_cache_;
    std::string pointer_mdf_ = "default.mdf";
    int pointer_frame_ = 0;
    formats::Rgba pointer_img_;     // pointer set, converted into the active palette when set (0x4500c0/0x44ff00 → 0x406810)
    int pointer_hx_ = 0, pointer_hy_ = 0;
    bool dialog_was_active_ = false;   // transition at the end of a dialog (update)
    bool leave_hover_ = false;   // pointer in the exit region "leaveStation" of the stations (callback 0x53df70)
    void leave_region_move(int x, int y);
    void screen_setup_pointer();   // 0x50a7c0: regions anew, check the mouse position at once
    std::vector<char> region_inside_;                         // per region of the active SDF: the pointer is inside it
    std::string region_screen_;                               // screen that region_inside_ belongs to
    // fonts by font ID of the original (FUN_00550840): 0..9 = FONTn.FON (bitmap), 100..104 = FONTn.AAF (antialiased)
    struct HudFont { bool aaf = false, ok = false; formats::FonFont fon; formats::AafFont a; };
    const HudFont* hud_font(int id) const;
    int font_height(int id) const;
    int text_width(int id, const std::string& s) const;
    int text_gap(int id) const;
    // onto = true: blend edge pixels with the existing picture (font directly into the button image, 0x446d90); otherwise against black (text buffer, 0x546594)
    void draw_text(formats::Rgba& img, int id, int x, int y, const std::string& s, formats::Rgb c, bool onto = false) const;
    // label of a menu button like FUN_00546210 (from 0x446d90/0x44b0c0/0x44a22d): centred with (width - (text width + 1)) / 2 and 3 + (height - (font height + 1)) / 2
    // onto as for draw_text: true in the main menu (0x446d90/0x44b0c0 write into the filled button image); not checked for the stations
    void draw_button_text(formats::Rgba& img, int font, int x, int y, int w, int h, const std::string& s, formats::Rgb c, bool onto = false, int dy = 3) const;   // dy: second offset of 0x546210
    void draw_label(formats::Rgba& img, int font, const MenuRect& r, const std::string& s, formats::Rgb c, int dy = 3) const;   // button label; the alternative display centres it in r
    void center_text(size_t first, const MenuRect& r) const;   // texts of the layer from first on belong centred into the field r
    mutable std::map<int, HudFont> hud_fonts_;
    // blinking of the targeted section in the target damage display (0x521fc6): level [0x5cdcec] (start 0x14000), direction [0x5cdcf0] (start −1),
    // last step [0x6035f8] (start 0). The original writes them while drawing, hence mutable here.
    mutable int32_t blink_level_ = 0x14000;
    mutable int blink_dir_ = -1;
    mutable uint32_t blink_last_ = 0;
    // sensor interference on the radar (0x50fb30, call 0x520230): fixed kind of interference (1/2/4) until expiry (-1 = calm)
    struct RadarNoiseState { int32_t until_ms = -1; int kind = 0; };
    mutable RadarNoiseState radar_noise_{};
    mutable uint32_t hud_rng_ = 1;
    formats::Rgb pal_color(int index) const { return pal_[size_t(index & 255)]; }
    formats::Rgb hud_rgb(int r5, int g5, int b5) const;      // palette colour that the exe chooses through table 0 (RGB555 -> index)
    int hud_index(int r5, int g5, int b5) const;
    int shade_index(int index, int level) const;             // table 1: index + brightness level -> index
    struct Billboard { std::string name, text; int color = 2; };
    std::vector<Billboard> billboards_;                       // message lines (mission objectives)
    int radar_display_ = 0;                                   // action 120: which widget a shared display shows
    // submenu of the prefix keys (action 44 alert 0x43aae0, 45 stations 0x43a000, 133 targeting mode 0x43ac20): own key level
    // (0x433de0/0x434970, only the menu keys and ESC → 48), title from SFA_GE.SDB, entries "key: action name" in the HUD widget submenu (bit 8)
    struct SubMenu { std::string title; std::vector<std::pair<int, int>> keys; std::map<int, std::string> labels; uint32_t until = 0;
                     std::vector<std::string> names;   // 0x5f8638: resource names of the entries (menu 41)
                     std::string res;                  // value level: resource [0x5f8a40] (empty = selection)
                     bool power = false;               // value level of menu 42 (callbacks 0x50b9d0/0x50b980, step 50) instead of 41
                     mutable int scroll = 0;           // [0x5f945c]: scroll position, limited while drawing (0x438860), 0 on removal (0x433f30)
                     std::string message; };           // 0x51ff20: text centred in the widget (menu 43 without a hail list)
    std::optional<SubMenu> submenu_;
    void open_submenu(int title_sdb, std::vector<std::pair<int, int>> keys, std::map<int, std::string> labels = {});
    void close_submenu();                                     // 0x433e10 → 0x433f30
    void open_dc_menu();                                      // action 41, 0x439e10
    void dc_value_level(size_t n);                            // actions 71–80, 0x439ae0
    void dc_step(int delta);                                  // actions 49/50 in menu 41
    void open_power_menu();                                   // action 42, 0x43a2e0
    void power_value_level(size_t n);                         // actions 61–70, 0x43a120
    void power_step(int delta);                               // actions 49/50 in menu 42 (0x4387d0/0x439010 with 0x50b9d0/0x50b980)
    void power_menu_switch(bool on);                          // actions 110/111, 0x439090/0x4390f0
    void power_level(const std::string& key, const std::string& title);   // value level with the power callbacks (0x4392b0)
    void power_switch(ShipInst& me, const std::string& key, bool on);   // 0x511a60 / 0x510e60
    void open_shield_menu();                                  // action 40, 0x439520
    void emergency_action();                                  // action 47, 0x43a510
    void emergency_action_on();                               // 0x4103a0
    void objectives_toggle();                                 // action 39, 0x439db0
    void open_hail_menu();                                    // action 43, 0x43a730
    void hail_select(int n);                                  // actions 122–131, 0x43a550
    uint32_t hail_at_ = 0;                                    // [0x5f8a3c]: hail after the selection (0 = none)
    std::map<int, int> action_color_;                         // 0x5f83b0: RGB555 per action, default 0x3e0 (0x435570), never reset
    bool has_submenu_widget() const;                          // 0x520030(ship, 8)
    void shield_segment_level(int n);                         // actions 55–60, 0x439190
    struct DcValue { int val = 0, max = 0, min = 0; bool listed = false, locked = false; size_t row = 0; };
    DcValue dc_value(const std::string& key) const;           // 0x439be0 → 0x40da80
    int radar_facing_ = 3;                                    // DAT_005cd778: view direction of the radar 0..3 (3 = front)
    float view_fov_ = 1.0471976f;                             // view [0x660548] +0x18: field of view (radians), zoom 0–2
    bool radar_long_ = false;                                 // key R: radar range
    const formats::Rgba* gfx_rgba(const std::string& name, bool transparent) const;
    // picture in the active palette. remap = true like FUN_00406960: load and convert through FUN_00406810 (index 0 stays 0, otherwise table 0
    // at RGB555 of the picture's own palette). remap = false like FUN_00446f20: loaded raw (0x4068c0), indices unchanged in the active palette.
    // cache per palette state (pal_gen_).
    const formats::Rgba* gfx_remapped(const std::string& name, bool transparent, bool remap = true) const;
    // button and bar image: loaded through 0x406960 (converted into the active palette), brought to w × h (0x5476c0, w or h ≤ 0: own size); index 0 transparent with transparent.
    // With sw, sh > 0 only the section (sx, sy, sw × sh) as 0x53dfd0, then to w × h
    bool button_hit(const std::string& gfx, int x, int y, int bx, int by, int w, int h, int sx = 0, int sy = 0, int sw = 0, int sh = 0) const;   // hit mask 0x559e30
    std::string nav_warp_name(const NavSystem& s) const;
    const formats::Rgba* gfx_fit(const std::string& name, int w, int h, bool transparent, int sx = 0, int sy = 0, int sw = 0, int sh = 0) const;
    std::map<std::string, formats::Rgba> gfx_cache_;
    int language_ = kLanguageGerman;   // language (language.hpp): automatically by SFA_??.SDB, otherwise options.cfg "language"
    int pal_gen_ = 0;   // counts changes of pal_tables_ (for gfx_remapped)
    std::map<std::string, data::ScreenDef> screens_;
    const data::ScreenDef* screen_def(const std::string& file) const;
    std::map<std::string, std::string> shipdef_files_;       // lower case ship name -> SHP path
    std::map<std::string, data::StringDb> sdb_;
    std::map<std::string, formats::Indexed> textures_;       // "ship id/file" -> image
    static std::string lower_name(std::string s);
    void place_default(ShipInst& s);
    void index_ships();
    int camera_index();
    int planet_object(const std::string& lower_name);   // create/find the external camera
    const data::Body* object_body(const ShipInst& o);
    void set_agent_object(game::PlanAgent& ag, int tg);   // 0x4aa690 from commands: controller+0x78 = object (ship or body)   // system body of a body object (body_radius > 0), otherwise nullptr
    // apply_scale: 0x514cd0 scales only if the flag of the model type in [0x603574] is set (setter open); proven in missions
    // (gdb M01: starbase 371.98 = 123.99 · 3), not in the VIDEO preview of the main menu (gdb 0x466ab0: Reliant 162.80 unscaled)
    int load_ship(const std::string& type_name, bool apply_scale = true);
    const data::StringDb& strings(const std::string& file);
    std::vector<uint8_t> read_rel(const std::string& rel) const;
    // dialog video (MVE from <root>/../cd-movies/movies/<mission>/<name>.mve), sound is fully decoded and queued at start
    struct Movie { formats::Mve mve; std::unique_ptr<formats::Mve::Player> pl; std::string name; double start_ms = 0; int shown = 0; bool done = false; formats::Rgba img;
                   std::vector<std::pair<int, std::string>> subs; };   // subtitles: (frame number, text; empty = clear) from <name>.gve
    std::unique_ptr<Movie> movie_;
    void update_movie();
    bool film_sound_ = false;      // sound track of the running film is queued
    std::vector<std::string> sound_cuts_;
    std::map<std::string, uint32_t> sound_cut_count_;
    void cut_sound(const std::string& channel);   // halt channel: discard what is queued, report the cut (take_sound_cuts)
    void cut_film_sound();
    // film for a name: <name>.mve, otherwise the cast variant <name>.<NNN> (NNN = number of the player line chosen last, e.g. G02CA005 → .005;
    // assumption from the files of the CDs, not read in the original); subtitles <name>.gve or <name>.g<NN>
    struct MovieFiles { std::string path, sub_ext; };
    MovieFiles movie_files(const std::string& name) const;
    int last_pick_ = -1;                                                  // number of the player line chosen last
    std::vector<std::pair<int, std::string>> load_subtitles(const std::string& movie) const;   // movies/<dir>/<name>.gve (German): lines "<frame>:<text>"
    bool subtitles_on() const { return !(opts_.sound_flags & 2); }
    bool speech_on() const { return !(opts_.sound_flags & 4); }
    int speech_prio_ = 0x7fffffff;      // [0x5d07fc]: priority of the running speech sound; free = 0x7fffffff (0x53ec9a)
    uint32_t speech_end_ = 0;           // end of the running speech sound (port: duration of the file or timer)
    // SPEECH off or file missing: the end is an entry of the event list (0x4107d0 at 0x53eff4/0x53f029, callback 0x53f190),
    // so it also stands still in the pause and in the message window and is shifted after the pause
    bool speech_timer_ = false;
    bool speech_over() const { return now_ >= speech_end_ && !(speech_timer_ && ev_halted()); }
    uint32_t speech_gen_ = 0;           // counts every new or aborted speech sound (end callback with status 1, 0x53ec90)
    std::vector<SoundPlay> sound_queue_;
    std::vector<std::pair<std::string, float>> sound_volumes_;
    int space_mission_num_ = -1;   // [0x5c52b0]: running mission (setspacemissionnum)
    MusicPlayer music_;
    CombatMusic combat_music_;
    void combat_music_fired(int attacker);   // weapon fired: enter the combatant (0x5259c0)
    double ship_health(int ship) const;
    int combat_music_delay_ = 0;   // shipsetcombatmusicdelay (stored, effect not resolved)
    std::map<std::string, std::shared_ptr<const formats::Pcm>> sound_cache_;

    // dialog (Dialog.c): choice of options, each calls a script procedure after being chosen
    struct DialogOpt { std::string text; int proc = -1; std::string media; script::Script* owner = nullptr; std::string node; int score = 0; int font = 100; };   // font: font on creation (0x542420 → +0x38, 0x40bbbc)   // node: target node (string instead of procedure number)
    struct Dialog {
        std::string title, movie, media_name;   // media_name: name of the message for the media callback (setdiamediacallback)
        bool media_sound = false;   // message with a running speech sound: its end callback (0x4093e0) comes in addition
        std::string node_media;   // medium of the node (film/sound/picture, 0x409040 → [0x5d8f44]): at its end once to the media callback (0x409e90)
        std::vector<DialogOpt> opts;
        bool active = false;
        script::Script* waiter = nullptr;
        script::Script* owner = nullptr;
        int hover = -1;
        // dialog tree (mmsayoptionx creates nodes in order, mmsayoption appends options; 0x40b9b0): root = title/movie/opts,
        // named nodes in nodes (lower case like _stricmp 0x598a60). saystart sets start node 0 (0x42673a → 0x4076e8):
        // sayrun starts at the first created node (first_node), even if it is named (e.g. M13X AlexRuthReadyB "n5e").
        // an option with the text "empty" is not shown but chosen automatically after the film.
        struct Node { std::string title, movie, speaker; std::vector<DialogOpt> opts; };   // speaker: saysettitle on creation (field +0, 0x406e50)
        std::map<std::string, Node> nodes;
        std::string building;
        std::string first_node;     // name of the first node created by mmsayoptionx ("" = unnamed root)
        bool has_first_node = false;
        bool entered = false;       // remembered by dialog_enter (nested sayrun in an option procedure)
        std::string pending_goto;   // saygoto(node) from an option procedure: enter after the procedure
        bool has_auto = false;
        DialogOpt auto_opt;
        // message window (mmsaymessage without film, 0x40b6b0/0x406a20): text "speaker: text", ends with the sound, on click/key or after saymsgtimeout
        bool message = false;
        uint32_t msg_until = 0;   // 0 = waits for click/key
        std::string speaker;      // speaker of the current node or of the message
        int message_y = 0;        // position of the message window ([0x5d8f58], 0 = vertically centred)
        bool node_text = false;   // node without a medium: text window "speaker: text" (0x409bf0 → 0x406a20), waits for space/ESC/click in the window
        bool node_sound = false;  // the medium of the node is a sound (media kind 1, 0x407e10): 0x409040 → 0x409300 plays it, 0x409d00 waits for its end
        std::string image_name;   // name belonging to image
        bool node_gfx = false;    // the medium of the node is a picture (media kind 3, %s.gfx): 0x409490 shows it full screen, 0x409d00 reports the end at once (0x409d99)
        formats::Indexed image;   // full screen shown last (media kind 3); stays until a film or picture replaces it or the dialog ends
        uint32_t sound_until = 0; // end of the sound (0 = does not end by itself, SPEECH off: [0x5d8f40] = 0, 0x409d6d)
        bool reply = false;       // sayreply (0x407530): only space/ESC (0x407600) or a click in the window (0x556070) end it
        bool say = false;         // from mmsaymessage (0x41b5b0 → 0x40b6b0): without the pause 0x440cf0
        // wait loop 0x40b7cd (without info line, 0x40b79e): through 0x5430e0 → 0x550cc0 it calls the picture body 0x444ea0, event list, timed calls,
        // ship tick and flight keep running (head measured 2026-12-22, the rest without pause statically 0x444f15; K77). Only the calling script is blocked (+0x8c |= 0x20, 0x41b5b9)
        bool body_runs = false;
        bool run = false;         // from sayrun (0x407620 → loop 0x4079b0)
    } dialog_;
    int msg_timeout_s_ = 0;
    struct QueuedMsg { std::string speaker, text, voice; };
    // info lines at the top (History.c): 0x40b4e0 wraps "speaker:  text" (font 100, width 0x203) and appends every line (0x416370 → 0x416460),
    // each expires after [0x5f6fb0] ms (timer 0x4107d0, callback 0x416270 removes the oldest); drawn by 0x40abf0
    struct InfoLine { std::string text; uint32_t until; bool more = false; };   // more: continues the line before (same message)
    std::vector<InfoLine> info_lines_;
    // window of the info lines [0x5ba5e8]: 0x40abe0 removes it, 0x40abf0 rebuilds it from the list (no window without lines, 0x40ac11).
    // Removed by: menu in a mission (0x44bf64/0x44c144), help (0x46dcc7/0x46e106), stations doX on entering and leaving (0x53d6f9/0x53d78e
    // etc.), log (0x40ad1f/0x40b278), film (0x4091c9) and picture (0x40951f) of a dialog, end of dialog after film/picture (0x407aa5, 0x40b86b).
    // Rebuilt by: new line (0x40ab62, 0x40b778, ship message 0x522b0c), expiry of a line (0x4162b4), setup of Science (0x5084c7)
    // and Engineering (0x40d225/0x40e7c9). Bit 8 of [0x5c93c8] ("bar off", 0x40b9a0) is off in the default 0x7341 and not rebuilt.
    bool info_shown_ = true;
    bool info_was_menu_ = false, info_was_help_ = false, info_was_nav_ = false, dialog_media_ = false, info_menu_mission_ = false;
    int add_info(const std::string& speaker, const std::string& text);   // 0x40b4e0: number of info lines (0 = suppressed)
    void draw_info(formats::Rgba& f) const;
    bool draw_info_panel(formats::Rgba& f) const;   // alternative display
    void draw_window_frame(formats::Rgba& f, int x, int y, int w, int h) const;   // window 0x543d00 with frame 0x44c8d0
    std::deque<QueuedMsg> msg_queue_;   // mmqmessage (list 0x5d900c)
    uint32_t msg_busy_until_ = 0;
    uint32_t timer_start_ms_ = 0;   // timerstart (0x5f6fc8, original: time())       // saymsgtimeout (0x5c01ac), seconds; 0 = no timeout
    void dialog_enter(const std::string& node);        // enter a node (root: "")
    void dialog_choose(const DialogOpt& o);            // carry out the choice (change node, call procedure, end dialog)
    void dialog_auto();                                // film ended / skipped: choose the hidden option or end the dialog
    void dialog_media_end();                           // 0x409e90: medium of the node ended → media callback with its name (0x409450)
    bool dialog_waiting_for_film() const;
    bool dialog_options_pending() const;   // the choice waits for the end of the film (0x408763)
    void dialog_skip_film();
    bool dialog_waiting_for_sound() const { return dialog_.node_sound && (dialog_.sound_until == 0 || now_ < dialog_.sound_until); }
    bool dialog_waiting_for_message() const { return dialog_.message && (dialog_.msg_until == 0 || now_ < dialog_.msg_until); }
    uint32_t sound_ms(const std::string& name) const;   // length of a loaded sound (0 = unknown)
    int score_ = 0;   // mission score
    formats::AafFont font_dialog_;
    bool font_loaded_ = false;
    void dialog_pick(int index);
    int dialog_hit(int x, int y) const;
    void dialog_hover_update();   // option under the pointer, per pass as 0x408a10
    std::vector<std::string> text_window_rows(const std::string& speaker, const std::string& text, int font, int& h) const;   // text window 0x406a20
    void draw_text_window(formats::Rgba& f, const std::string& speaker, const std::string& text) const;
    int text_window_y(int h) const;
    bool text_window_hit(int x, int y) const;
    std::vector<std::string> dialog_option_wrap(size_t index) const;   // unshortened (0x544340)
    std::vector<std::vector<std::string>> dialog_option_lines() const;
    void draw_dlg3x3(formats::Rgba& f, int x0, int y0, int w, int h) const;
    std::vector<std::string> dialog_lines() const;
    void draw_dialog(formats::Rgba& frame) const;

    struct Torpedo { game::Vec3 pos, vel; int owner; double life; double born_ms = 0; bool plasma = false; std::array<int, 3> color5{30, 24, 6}; double eff = 1.0; int inside = -1;
                    game::Vec3 dir{0, 0, 0}; double speed = 0, vmax = 0, acc = 0;
                    int guide = -1; game::Vec3 rot{0, 0, 0}; double av = 0, aa = 0; int frame = 0; int64_t frame_ms = -1; };   // frame/frame_ms: sprite copy +0x10/+0x8 (0x57eca0)   // target search 0x488470: target ship (plan +0x40), turn vector +0x4c, +0x70/+0x74 (original units)   // 0x4876f0: direction +0x58, speed +0x64, at most +0x68, acceleration +0x6c (per tick)   // inside: ship in whose shield the torpedo sits (+0x4); eff: effectiveness of the tube at launch (torpedo +0xb0, 0x52ddf4)
    std::vector<Torpedo> torpedoes_;
    // warp flash (warp.c, list [0x607188]): 0x53f280 creates an entry when a ship disappears, position = ship node +0xbc,
    // system = sector +0x288 … (0x5370c0). frame = image +0x10 of the sprite copy (0 = warp01), last_ms = +0x8 (−1 = never advanced yet),
    // fresh = +0x28 (1: not drawn in the first frame).
    struct WarpFlash { std::string system; game::Vec3 pos{0, 0, 0}; int frame = 0; int64_t last_ms = -1; bool fresh = true; bool arrival = false; int64_t born_ms = -1; };   // arrival/born_ms: remaster only
    std::vector<WarpFlash> warp_flashes_;
    void tick_warp_flashes();                                               // 0x53f490 in the ship tick 0x5228a0 (0x522926)
    // phaser beam (Phaser.c, 0x46f830): at most 17 at the same time. A flying segment of length 400 (+0x8c) from start (+0x0) to tip (+0xc)
    // in direction dir (+0x40) with speed = PrimaryVelocity · 20 (+0x34); prev = tip of the previous frame (+0x18). Lifetime life (+0x78),
    // age (+0x74), hit = flag 2 (+0x7c). Model PHASER1.LWO at the start, cut off from z > len (0x46f410).
    struct Beam { int owner, bank; std::string system; std::array<uint8_t, 3> color; game::Vec3 start, tip, prev, dir;
                  double speed = 0, len = 400, age = 0, life = 1050, eff = 1.0; bool hit = false;
                  int passed = -1;      // beam+0x30: ship whose shield the beam has passed through (0x46f3f5)
                  bool start_light = true;      // beam+0x28: light at the start, deleted in the first tick with age > 0 (0x46eac1–0x46ead8)
                  uint64_t light_serial = 0; };   // order in which the lights were created (global list [0x615540], newest at the front)
    std::vector<Beam> beams_;
    struct Shot { uint64_t id = 0; int owner = -1, hit_ship = -1; std::string system; std::array<float, 3> from{}, along{}, hit{}; game::Vec3 tip{}; double born_ms = 0, hit_ms = -1; std::array<uint8_t, 3> color{}; bool burns = false; std::array<float, 3> into{}; };
    std::vector<Shot> shots_;               // display only (RemasterView::Shot): last shots, positions in ship space; id = Beam::light_serial
    bool true_station_size_ = false;
    game::Vec3 place_near(int ship, int ref, const game::Vec3& offset) const;   // position of the reference + offset, outside enlarged stations
    game::Vec3 clear_of_station(int ship, const std::string& sys, game::Vec3 p) const;
    std::map<std::string, game::MountSet> phaser_mounts_;
    int phaser_mounts_revision_ = 0;
    double mount_limit_ = 60;
    unsigned mount_turn_ = 0;
    std::optional<game::Bank> side_mount(int ship, const game::Vec3& at, bool fore) const;   // spare bank at the matching phaser point
    // explosion 0x411de0 with image and light (hull hit of the phaser 0x46f1ab and of the torpedo 0x52dc23, end of torpedo life 0x52eda2):
    // point light 0.075, range 128. With a ship: position in ship space, computed into the world per frame (0x411f50/0x412060);
    // without a node (ship = −1) world position. Tick 0x4120a0: animation over → everything gone (also the light);
    // otherwise strength −0.00375, below 0 → 0 = off, counter 0..7 chooses the colour (gradient 0x5eed70). Without an image set (set = −1) the object stays.
    struct HitLight { int ship = -1; std::array<float, 3> local{}; float strength = 0.075f; int counter = 0; uint64_t light_serial = 0;
                      float size = 0; int type = 0, set = -1; game::ExplosionAnim anim;
                      std::array<float, 3> part_local{}; };   // position in the space of the inner node (+0), for 0x412130
    // 0x411de0 with light switch 1 (all callers); tone = kind of sound for 0x411590 (table 0x5babc0), system = sector of the caller
    void add_hit_light(int ship, const std::array<float, 3>& p, float size, game::ExplosionType type, int tone, const std::string& system,
                       int part = -1);
    // 3D sound 0x46fd40 at world position p (sector filter view_system_, distance attenuation d² ≤ 15000², stereo position) on channel ch
    bool play_spatial_sound(const std::string& name, const std::array<float, 3>& p, const std::string& system, const std::string& ch);
    // 3D sound 0x411590 → 0x46fd40 at world position p; callers 0x411de0 (explosion) and 0x50f0a0 (shield flash, sound kind 2 phaser / 3 torpedo)
    void play_explosion_sound(int tone, const std::array<float, 3>& p, const std::string& system);
    // handles [0x5eed78 + (kind · 2 + i) · 4]: loaded until the end callback 0x411780 (only after being played in full); a handle
    // not played (other sector, volume 0) stays loaded until 0x52fe40 rewinds it. Removal 0x411c70 at simstop.
    struct ExplosionSoundSlot { bool loaded = false, playing = false; uint32_t end_ms = 0; };
    std::array<std::array<ExplosionSoundSlot, 2>, 7> explosion_sound_slots_{};
    void release_hit_lights(int ship);                              // 0x412130: object is being removed → explosions stay at a fixed world position
    void apply_ship_animation(ShipInst& s);                         // 0x4404d0: apply the current LWS frame to s.model and s.lods
    void set_ship_animation(ShipInst& s, const std::string& trig);  // 0x512f30 → 0x43eb50: start the model animation of the stage/sequence
    void step_ship_animation(ShipInst& s, uint32_t dt_ms);          // 0x51f4c0 → 0x440740: frame step and transition :next
    const game::ExplosionTable& explosion_table();                  // 0x411790: gfx/explos/explos.cfg
    const render::SpriteTexture* explosion_texture(const HitLight& hl) const;
    void step_hit_lights();                                         // 0x4120a0
    std::vector<HitLight> hit_lights_;
    // flying debris pieces2 and flying spare parts (0x52a340 → object list 0x46a0b0 kind 0, newest at the front); tick and expiry step_debris
    std::vector<Debris> debris_;
    void blowup_parts(int ship, const std::vector<int>& removed);   // 0x529aa0–0x529ee8 per detached root
    void step_debris(int frame_ms);                                 // 0x468880 (lifetime, flight) and 0x468720 (expiry, explosion)
    // particles and sources of the spare parts (0x52a6c0 → 0x411540, lists 0x6030e4/0x6030e8); switch 0x4702c0 on shipsethidden
    game::ParticleSystem particles_;
    void set_ship_hidden(ShipInst& s, int ship, bool on);           // 0x52b680: +0x1cc bit 0x400000 and 0x411580 → 0x4702c0
    void step_particles(int frame_ms);                              // 0x4703d0 (frame sequence 0x444f5f)
    game::ExplosionTable explosions_;
    bool explosions_loaded_ = false;
    mutable std::map<std::string, render::SpriteTexture> explosion_textures_;   // key: image name + palette state
    uint64_t light_serial_ = 0;
    void step_beams(double dt_ms);                         // 0x46ea80 (tick) and 0x46f1f0 per ship (hit test)
    bool beam_hit_ship(Beam& b, int k, const game::Vec3& origin, double max_len, bool model_only);   // 0x46f350 → 0x46ef40
    formats::Lwo beam_base_;                                  // OBJECTS/PHAS/OBJ/PHASER1.LWO
    bool beam_loaded_ = false;
    std::array<uint8_t, 3> beam_color(const std::string& name, bool disabling) const;
    struct Handler { script::Script* s = nullptr; int proc = -1; };
    std::map<int, Handler> death_handlers_, damage_handlers_, disable_handlers_;
    std::vector<std::array<int, 4>>* damage_notices_ = nullptr;   // tests: calls of the hit observer
    void toggle_tractor(int ship);
    void tractor_activated(int ship);   // 0x5281c0: callback after the beam has come up
    void tractor_release(int ship);     // 0x528640
    void tractor_engage(int ship, int target);   // 0x528040: bring up the beam with a hold point (callback 0x5281b0)
    void drag_tractored();
    // tractor beam image (list [0x607140], 0x20 bytes): own +0x0, target +0x4, node +0x8 (copy of TRACTOR.LWO), length +0x14;
    // new beams at the front of the list (0x53e62c–0x53e648), tick in list order (0x53e9b0)
    struct TractorBeam { int own = -1, target = -1; game::TractorBeamFx fx; game::Vec3 pos{0, 0, 0};
                         game::Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1}; };   // initial rotation: identity (0x53e557 → 0x57ca70 clones TRACTOR.LWO with 0x57ba40 → 0x57b1e0)
    std::vector<TractorBeam> tractor_beams_;
    formats::Lwo tractor_base_;                               // OBJECTS/TRAC/OBJ/TRACTOR.LWO (0x53e490: object "Trac")
    bool tractor_base_loaded_ = false;
    void tractor_beam_create(int own, int target);            // 0x53e510
    void tractor_beam_remove(int own);                        // 0x53e8f0 → 0x53e910
    void tractor_beam_place(TractorBeam& b);                  // 0x53e820 / 0x53e9d0: attachment, length, orientation
    void step_tractor_beams();                                // 0x53e9b0 in the ship tick 0x5228a0 (0x52292b)
    game::FlightFlags flight_flags(int ship) const;
    game::Vec3 tow_position(int ship, int own, const game::Vec3& proposed);   // 0x4df940   // state for the movement step 0x4c67c0
    struct SysHandlers { script::Script* s = nullptr; int begin = -1, exit = -1; };
    std::map<std::string, SysHandlers> sys_handlers_;           // key: resolved system name
    std::map<std::string, std::string> sys_alias_;              // e.g. "starbase" -> "s1022" (from ssBegins1022)
    std::map<std::string, std::string> sys_names_;              // system file -> name as registered in the script ("Starbase")
    std::string view_system_;                                   // displayed sector [0x603d38/0x605038] (0x536e60); new ships take it over (0x5104e0 → 0x536ff0)
    struct UseHandler { script::Script* s = nullptr; int proc = -1; };
    UseHandler default_enter_, default_exit_;                   // setdefaultentercall 0x5347c0 [0x603d6c/0x606518], setdefaultexitcall 0x5347d0 [0x606510/0x606b54]
    std::map<std::string, UseHandler> activate_handlers_;      // setactivatehandler
    bool use_allowed(const std::string& resource, int target, int ship = -1);   // ship < 0: player ship
    std::map<int, UseHandler> scan_handlers_;                  // shipsetscan per ship
    void scan_target();
    void launch_probe();
    void fire_probe(int ship);   // 0x51e960: launch probe (torpedo, probe object, flight to target +0x438)
    void use_transporter();                                // action 36 → 0x52b210 (switch on or use resource "Transporter")
    int transporter_use(ShipInst& me);                     // 0x51c8c0 useTransporter: 0 = beamed, otherwise 1
    int subtable_lookup(const ShipInst& t, int i, bool weapon_names) const;   // 0x512630/0x5125e0 for entry i of the subsystem table
    void set_target(ShipInst& me, int t);   // 0x528d00
    void set_subtarget(ShipInst& me, int type, int idx);                     // 0x5290e0 (entry belongs to the current target)
    void open_subtarget_menu();                                              // action 46, 0x439840
    void pick_subtarget(int n);                                              // actions 92–99, 0x439710
    void next_subtarget(ShipInst& me);                                                   // action 18, 0x528ef0
    std::map<std::string, UseHandler> use_handlers_;            // setusehandler: "comm", "phasers", ... of the player ship
    UseHandler warp_pre_, warp_success_, warp_complete_;       // prewarp / setwarpsuccess / setwarpcomplete
    std::string system_display_name(const std::string& file);   // NAME from the system file (getsystemname)
    void player_warp();                                          // key G: choose warp destination, check, jump
    mutable std::map<std::string, std::string> sys_by_name_;   // system name from the .SYS → file ID
    std::vector<std::string> warp_added_;   // warpaddsys/warpdelsys (0x422dd0/0x422f90): warp destinations of the navigation
    bool warp_added_used_ = false;
    const std::vector<std::string>& warp_targets() const { return warp_added_used_ ? warp_added_ : warp_list_; }   // without warpaddsys (mission 1): all registered systems
    std::vector<std::string> warp_list_;                        // known systems (order of registration) – key G
    std::string resolve_system(const std::string& name) const;
    std::weak_ptr<script::Script::SyncFrame> enter_system(int ship, const std::string& new_system);
    void step_ai();
    void step_target_loss(int ship);   // 0x51e000 loss of target in space colour (ship tick 0x51f75b, damResSensors 0x51dff5)
    bool target_hidden_ = false;       // [0x603ca4]
    uint32_t target_hide_until_ = 0;   // [0x603ac0] (engine clock instead of 0x5520a0)
    bool step_camera_follow(int ship);
    void halt_ship(int ship);            // 0x5286b0: desired v, desired ω, +0x308, +0x314 = 0 (motion node+0xb0 stays)
    void step_logbook_scene();           // 0x432d0d–0x432de7 per frame
    void fade_out_logbook_scene();       // 0x432f1a: 0x424250(250 ms) from the hardware palette to black
    void end_logbook_scene();            // 0x432f59–0x432f92: view back, "off" to ship and camera, halt, 0x424290(700 ms) from black   // CameraFollowPlan per tick; false = no follow-up plan
    double ai_max_speed(const ShipInst& sh) const;   // 0x4c31b0 (units/s)
    void start_follow(int ship, int target);          // 0x480eb0
    bool step_ai_follow(int ship);                    // FollowPlan per tick; false = no following active
    void start_stop(int ship, bool then_off = false); // 0x482180 → 0x49cac0; then_off: 0x4821d0 → 0x49d010 (StopThenAIOff)
    bool step_ai_stop(int ship);                      // plan "Stop" per tick; false = not active
    bool step_ai_coast(int ship);                     // plan "CoastThenStop" 0x4a6550 per tick (ai_action "coastthenstop")
    void start_fly_in_direction(int ship, const game::Vec3& dir, float speed);   // 0x480af0
    void order_crash_into(int ship, int target);   // command "crashintoobject" 0x480730
    bool step_ai_fly(int ship);                       // plan "FlyInDirectionPlan" 0x48c290 per tick (ai_action "flyindirection")
    bool step_ai_plan(int ship);                      // plan tree AI (PRoot 0x4a5380 and leaf plans); false = no plan active
    game::ManeuverRules maneuver_rules(int ship);     // rule factories of the engine for the leaf setups
    game::AttackPlanHooks attack_hooks(int ship);     // callbacks for build_attack_root (root setup, watchers, manoeuvres)
    game::PlanPtr wait_afar_plan(int ship);           // plan "WaitAfar" 0x4a15d0 (message 7 of MonitorTarget)
    game::RulePtr wait_rules(int ship, double r_near, double r_far);   // setup 0x4a0fd0: RSlowToStop, RUpdateShipCoords, FindEnemyTarget
    std::map<int, std::unique_ptr<game::PlanAgent>> plan_agents_;   // agent per AI ship (controller +0x34)
    std::map<int, std::map<int, game::TrackRecord>> plan_tracks_;   // detection records per agent (chain agent+0x130) and target (+0x44)
    // learning data per key (list [0x5c9cb4], search 0x478020 case-insensitive, creation 0x4777f0 with the directory of the first
    // ship). nullopt = file missing or discarded (0x477a00 returns 0, all counts 0).
    std::map<std::string, std::optional<game::LearnData>> lrn_cache_;
    const game::LearnData* lrn_entry(const ShipInst& own, const ShipInst& enemy, std::vector<std::string>* log);
    game::FncTargetInput fnc_target_input(int ship);   // feature sources of FncTarget 0x488c70 for agent+0x50/+0x54
    game::Ran2 ai_rng_;   // common random sequence for manoeuvres and weapons of this game instance
    int ai_frame_ = 0;                                // frame counter [0x5c3e64] (0x440cb0); in the port one frame per fixed tick
    game::TrackView track_view(int observer, int target) const;   // inputs for 0x470db0/0x4716c0
    const game::TrackRecord* plan_track(int ship);    // 0x4aaa70 for agent+0x54, updated once per frame (0x4716c0)
    // AI difficulty [0x5c9cbc]: only 0x46c150 sets it (options.cfg "difficulty" 0x445f62, options menu 0x46c85e), from the
    // difficulty flag 0x400 → 1, 0x800 → 2, otherwise 0; setter 0x474d70 limits to 0..[0x5c9cc0] = 2. Start value 0 = flag 0x200.
    int ai_difficulty() const;
    game::ReplanInput replan_input(int ship);           // inputs of 0x49a710 (S = ship, Z = ai_target, present)
    bool step_ai_xstop(int ship);                     // plan "XStop" 0x4a0f40 per tick (ai_action "xstop"); false = not active
    void update_path(int ship);                       // 0x4c7d1c → 0x4a9c20 after the movement step
    void avoid_obstacles(int ship, int ref, game::Vec3& pos, game::Vec3& dir);   // 0x4c0870 avoidance (mode bit 1): ships, celestial bodies, phaser beams, torpedoes
    void avoid_ships_warp(int ship, game::Vec3& want, game::Vec3& fwd);   // 0x4c2890 → 0x4c1950: avoiding ships in RWarpOut
    bool step_ai_goto(int ship);   // GoToPlan per tick (RGoTo, RUpdateShipCoords, movement step); false = no goto active
    void cycle_target(int richtung = 1);
    std::vector<int> target_list_order();   // ship and object list in the order of the original (0x510440, 0x4683d0)
    int pick_target(int (*pick)(const std::vector<game::TargetSlot>&, int, int), const std::vector<game::TargetSlot>& slots, int current, int dir);
    void station_cycle_target(int richtung);   // NEXT/PREV of the stations (0x528b10/0x528c00), with celestial bodies
    void nearest_enemy();
    bool player_shot_blind(const ShipInst& me, int target, int max_stage) const;   // 0x502490: blind shot (0x501740/0x5017c0)?
    // Would a shot of the player now be aimed at the target (otherwise it fires blindly straight ahead)? The same checks as fire_phasers/fire_photon without
    // reload time, effect and random; 0 no, 1 at the ship, 2 at the subtarget. Display only
    int weapon_locked(int ship, bool photon) const;
    bool keys_to_ship() const;   // flight without menu, station, dialog or console
    int aim_mode_locked(int ship, bool photon, const std::vector<bool>& online) const;   // the same for a shot along the view direction (targeting mode)
    void fire_phasers(int attacker, const game::Vec3* aim_at = nullptr);   // aim_at: aim point of the AI (0x4ffa30) instead of the target position
    void fire_photon(int attacker, const game::Vec3* aim_at = nullptr);
    void spawn_phaser(int ship, int bank, const std::optional<game::Vec3>& dir, const game::Bank* mount = nullptr);   // 0x46f4f0 (bank direction) / 0x46f560 (dir)
    void spawn_photon(int ship, int bank, const game::Vec3& dir, int target);    // 0x52ddc0
    bool ai_aim_point(int attacker, int target, game::Vec3& out);   // 0x4ffa30: subtarget or attack point; false = no shot
    // 0x4feb50/0x4fade0: world position of the attack point of ship t closest to from (0x4fe810/0x4871c0); without a point the ship position
    game::Vec3 attack_point_world(int t, const game::Vec3& from) const;
    // 0x5014d0: world positions of shooter's subtarget on ship t at the closest attack point; empty without or with a destroyed subtarget
    std::vector<game::Vec3> subtarget_points(int shooter, int t) const;
    double weapon_efficiency(const ShipInst& s, bool secondary, int bank) const;
    bool weapon_bank_online(const ShipInst& s, bool secondary, int bank) const;    // subresource of the bank switched on (flag 2)   // 0x525900/0x525920 → 0x510930
    game::Lead aim_lead_for_bank(const ShipInst& sh, int bank_idx, const ShipInst& tg, bool photon, const game::Vec3* aim_at = nullptr) const;   // aim_at: aim point instead of the target position
    std::optional<game::Vec3> weapon_lead_point(const ShipInst& sh, const ShipInst& tg, bool photon) const;   // 0x4f6ff0: lead point for PHLK/PTLK
    void sync_combat(ShipInst& sh);                        // combat values (hull, disabler, shield segments) from the power grid
    void destroy_ship(int victim);   // 0x526020: start the death phase (hit, blowshitup, crash)
    void finish_ship(int victim);    // 0x5260d0: after the dying phase, out of the ship tick
    void player_death_camera(int victim);   // 0x526960: external camera becomes player ship and view
    bool player_is_camera() const { return player_ >= 0 && size_t(player_) < ships_.size() && ships_[size_t(player_)].camera; }
    struct OutcomeFlags { bool destroyed = false, newly_disabled = false; };
    OutcomeFlags apply_outcome(int victim, const game::DamageOutcome& out);
    void ship_disabled_events(int ship);   // newly disabled without a hit: log, shipsetdisabledmsg, shipsetdisablehandler
    void notify_disable(int ship, bool disabled);   // state observer 0x5101c0 → 0x419340: shipdisablehandler(ship, 1/0)
    bool torpedo_hits_ship(size_t ti, int k, const game::Vec3& from);   // 0x52d850 step for one ship; true = torpedo used up
    void hit_events(int victim, int attacker, int damage, OutcomeFlags h, bool dis);   // log, messages, disable/death handlers of a hit
    // hit observer 0x510220 → 0x419450: shipdamagehandler(victim, damage, weapon kind, attacker)
    void notify_damage(int victim, int damage, game::WeaponKind kind, int attacker);
    // 0x52ebd0/0x52e530; eff_bonus < 0 = unknown (torpedo +0xae)
    void area_damage(const std::string& sys, const game::Vec3& point, double radius, int damage, int eff_bonus, double weapon_eff, int attacker,
                     int no_shield, int exclude, game::WeaponKind kind, game::HitMode mode);
    void area_damage_ship(int k, const game::Vec3& point, double radius, int damage, int eff_bonus, double weapon_eff, int attacker,
                          int no_shield, game::WeaponKind kind, game::HitMode mode);   // 0x52e530 for one ship (from the distance test on)   // take the result of a hit over into the ship (without sound/handlers)
    void collision_hull_hit(int ship, int damage);   // "Hull Body" (0x512630 with 0x5ccd50) gets damage in mode 4 (near a planet, crash)
    void step_torpedoes();
    std::set<int> held_;                    // pressed keys (SDL scancodes)
    std::set<int> held_dik_;                // pressed keys as DirectInput codes (+ mouse 0x100/0x101) for held actions
    std::map<int, std::pair<InputEvent, uint32_t>> poll_repeat_;   // 0x44d9e0: held polled key (number pad, Alt, Ctrl) → next repetition
    bool shift_held() const { return held_dik_.count(0x2a) || held_dik_.count(0x36); }   // 0x434259/0x434266: key table 0x61b5c0 + DIK 0x2a/0x36
    bool caps_lock_ = false;
    std::optional<InputEvent> dead_key_;   // dead key at the front of the queue 0x611890 (0x55bc00/0x55c000 return −1 until the next key is there)
    bool dead_shift_between_ = false;      // a shift key in between (0x55c103: entries 0x2a/0x36 skipped)
    std::vector<uint8_t> intro_fb_;   // menu picture under the opening window   // [0x5d129c] bit 2, start GetKeyState(VK_CAPITAL) & 1 (0x55b26a)
    KeyBindings bindings_;
    std::set<int> active_actions_;                   // actions held right now (for the log only on change)
    bool action_held(int id) const { return bindings_.direct_held(id, held_dik_, shift_held()) || joy_action_held(id); }
    struct MouseFire { bool held = false, pressed = false; };   // pressed: even a short click between two polls fires once
    std::array<MouseFire, 2> mouse_fire_{};   // left, right (port only, mouse_button with kMouseFire)
    bool mouse_fire_view() const;
    bool over_screen_edge() const;
    int bench_request_ = 0;
    bool bench_sync_ = false;
    bool fps_request_ = false;
    bool god_ = false;
    bool movie_mode_ = false;  // console "movie": the player ship can be damaged, but nothing on it fails (PowerNet::limping)
    std::vector<RadarZone> radar_zones_;
    // factor of all damage; 0 = invulnerable, as shipsetarmorrating 0 of the scripts
    // port addition: the enlarged station (ShipInst::grown) easily stands in the line of fire. Shots of the player at a friendly one do nothing and are
    // not reported to the script unless it is the target.
    bool spared(int victim, int attacker) const {
        const ShipInst& v = ships_[size_t(victim)];
        return v.grown > 0 && v.friendly && attacker >= 0 && attacker == player_ && ships_[size_t(attacker)].combat.target != victim;
    }
    float armor_of(const ShipInst& s) const { return god_ && player_ >= 0 && size_t(player_) < ships_.size() && &s == &ships_[size_t(player_)] ? 0.f : float(s.def.armor_rating); }
    std::optional<ShotRequest> shot_request_;
    bool joy_action_held(int id) const;     // joystick button 1–8 held whose direct code (never Shift, 0x434773) is on the action
    JoyState joy_;
    std::optional<JoyCal> joy_cal_;         // calibration of device 0, set = flag [0x5f8340] (0x433d73, read 0x433d90)
    bool joy_on_ = false;                   // [0x5c3e74] "use joystick": options.cfg "joystick" (0x445c5e) or switch (0x443150)
    // calibration 0x46b480: a blocking loop in the original, here one pass per menu frame. step 1–3 = text 0xdd/0xde/0xdf
    // (top left, bottom right, centre), release = waiting for the release; p = xmin, ymin, xmax, ymax, xCentre, yCentre; x0/y0 = start value / 64
    // for joy001.flc (0x46b890), cx/cy its window position
    struct JoyCalib { int step = 0; bool release = false, toggle = false; std::array<int, 6> p{}; int x0 = 0, y0 = 0, cx = 0x89, cy = 0xb7; };
    JoyCalib joy_calib_;
    void joy_menu_button(int i);            // page CONTROLS: 0 USE JOYSTICK (0x46b2b0), 1 RECALIBRATE (0x46b350)
    void joy_calib_start(bool toggle);      // 0x46b480 up to the first wait
    void joy_calib_poll();                  // one pass of the loop (0x433920, window 0x46b930)
    void joy_calib_end(bool ok);            // conclusion: result to 0x443150, click of 0x46b350
    std::array<int, 12> joy_state_{};       // 0x5fa530…: 0 released, 1 newly pressed, −1 held (0x44daa0)
    std::array<uint32_t, 12> joy_repeat_{}; // 0x5fa5a8…: next repetition (0x44da12: +0x1f4)
    void poll_joystick();                   // 0x44d9e0 Index 18–29
    void log_held_actions();
    // console
    bool console_ = false;
    bool quit_ = false;
    std::string console_input_;
    std::vector<std::string> console_history_;
    int console_history_pos_ = -1;
    int console_scroll_ = 0;
    void console_key(const InputEvent& e);
    void draw_console(formats::Rgba& f) const;
    std::ofstream log_file_;
    double flight_accum_ = 0;
    uint32_t flight_last_ms_ = 0;
    uint32_t frame_last_ms_ = 0;
    uint32_t held_poll_next_ms_ = 0;   // 0x4341f0: held keys only every 100 ms ([0x5c3228] = GetTickCount + 100)
    bool rot_key_step_ = false;        // [0x5f9d00]: turn step 0x4372b0 in this call of 0x4341f0 (then no decay 0x4345c0)
    void step_flight_ticks(uint32_t now);

    std::vector<std::string> log_;

    std::vector<uint8_t> load_asset(const std::string& dir, const std::string& name, const char* ext);
    std::string find(const std::string& rel) const;
    bool op(script::Script& s, const script::OpInfo& o);
    bool op_impl(script::Script& s, const script::OpInfo& o);   // dispatcher to the command groups (script_ops*.cpp), otherwise stub
    // command groups: true = the command belongs to the group and has been executed
    bool ops_game(script::Script& s, const script::OpInfo& o, const std::string& n);     // script_ops_game.cpp
    bool ops_screen(script::Script& s, const script::OpInfo& o, const std::string& n);   // script_ops_screen.cpp
    bool ops_audio(script::Script& s, const script::OpInfo& o, const std::string& n);    // script_ops_audio.cpp
    bool ops_dialog(script::Script& s, const script::OpInfo& o, const std::string& n);   // script_ops_dialog.cpp
    bool ops_util(script::Script& s, const script::OpInfo& o, const std::string& n);     // script_ops_util.cpp
    bool ops_ships(script::Script& s, const script::OpInfo& o, const std::string& n);    // script_ops_ships.cpp
    bool ops_space(script::Script& s, const script::OpInfo& o, const std::string& n);    // script_ops_space.cpp
    ShipInst* ship_at(int h) { return h >= 0 && size_t(h) < ships_.size() ? &ships_[size_t(h)] : nullptr; }   // handle → ship (nullptr = none)
    // K79: dismantled or deleted ship – in the original the handle entry is zeroed (0x526c90 → 0x430020), 0x431290 returns 0 and the
    // command aborts through 0x429720 (message per command, %d = handle). Likewise handle 0 and handles outside the list (no prior check for 0).
    // K79 group 3: commands with a silent 0 path (only a message through 0x54d790 or nothing at all) treat a dismantled ship like none
    // three searches through the handle table 0x5f82c0: ship (0x431290, type 1), object (0x431480, type 2: celestial body, loadobject), both
    // (0x431600, 0x4314f0, 0x4302a0, 0x430220). The external camera is a ship in the original (0x5104e0).
    static bool is_ship_type(const ShipInst& sh) { return sh.camera || !sh.def.id.empty(); }
    ShipInst* live_any(int h) { ShipInst* sh = ship_at(h); return sh && !sh->combat.handle_gone ? sh : nullptr; }
    ShipInst* live_ship(int h) { ShipInst* sh = live_any(h); return sh && is_ship_type(*sh) ? sh : nullptr; }
    ShipInst* live_object(int h) { ShipInst* sh = live_any(h); return sh && !is_ship_type(*sh) ? sh : nullptr; }
    void fail_if_gone(script::Script& s, int h, const char* msg, bool or_object = false) {   // or_object: if it does not find the ship, the original also searches for an object
        if (or_object ? live_any(h) : live_ship(h)) return;   // handle 0 and everything without a ship entry: 0x431290 → "ship not of TAG_SHIP.", 0 → abort
        char b[192]; std::snprintf(b, sizeof b, msg, h < 0 ? 0 : int32_t(uint32_t(h + 1) | 0xC0000000u)); s.fail(b);   // handle as to_handle
    }
    void fire(const KeyBinding& k);
    // navigation station (nav_overlay.cpp; original: region "Navigation" → doNav 0x53d880 → loop 0x4541f0)
    std::unique_ptr<NavStation> nav_;
    int nav_button_down_ = -1;                 // pressed button: 0 ENGAGE, 1 COURSE, 10..15 position, 20..25 rotate
    bool nav_slider_drag_ = false;
    bool nav_map_drag_ = false;                // the map is being rotated with the mouse (0x539640 state 1)
    int nav_drag_x_ = 0, nav_drag_y_ = 0;
    uint32_t nav_press_ms_ = 0;                // time of the press in the map field (0x60709c), for the short click < 125 ms
    uint32_t nav_repeat_ms_ = 0;
    std::vector<NavKnown> nav_known_;                 // known systems 0x606b30 from all systems/*.sys
    mutable std::vector<int32_t> nav_sector_;         // star table of the sector view (0x533290) for nav_sector_q_
    mutable std::array<int, 3> nav_sector_q_{-1, -1, -1};
    mutable std::map<std::string, formats::Lwo> nav_models_;   // marker models from objects/<name>/<name>_def.lws (loader 0x53b060)
    bool cd_list_has(const std::string& name);                 // name is in CDLIST.LST
    // bridge stations (station.cpp, station_*.cpp): overlay like the navigation, the flight keeps running (0x53d670 → 0x550cc0 → 0x444ea0), held keys rest
    enum class Station { None, Comm, Engineering, Helm, Science, Library, History };
    Station station_ = Station::None;
    Station info_was_station_ = Station::None;   // changing removes the info line window (info_shown_)
    struct CommUi {
        int sel = -1;                      // chosen list index (0x5d8b34), −1 = none
        int scroll = 0;                    // first visible entry of the mission objective window ([6])
        int bar_hold = 0;                  // held bar action 2..6
        uint32_t bar_next_ms = 0;
        bool hail_press = false;           // HAIL pressed
        std::vector<int> list;             // hail list on opening / last (a change clears the selection)
        uint32_t t0 = 0;
        render::Mat3 view_rot = kViewerRot;   // position of the viewer (0x466db0 on every selection, rotation values 24/6)
        uint32_t view_tick = 0;
        bool logo_raw = true;              // placeholder from the setup: raw (proven by image), converted after the first change of selection
    };
    CommUi comm_ui_;
    struct CommGoals { size_t start = 0; int drawn = 0; bool bar = false; int thumb_y = -1; };   // mission objective window: first entry (raw), drawn, bar on, thumb
    CommGoals comm_goals() const;                                                              // 0x405240/0x405080/0x4055a0
    // power slider 0x50bda0 (Helm vertical, Engineering horizontal); flag +0x14 bit 0 = vertical with value = maximum allocation − allocation
    struct PowerSlider { int res = -1; bool vertical = true; int range = 0, value = 0, lo = -1, hi = -1, amax = 0;   // limits −1 = none (0x50c050)
                         bool down = false; int zone = 0, grab = 0; uint32_t poll = 0, press = 0; };
    struct SliderGeom { int x, y, len, thick, knob; };   // track from (x, y), length in running direction, thickness across, handle size
    void power_slider_bind(PowerSlider& sl, const ShipInst& me, int res);                                   // 0x50bcd0
    void power_slider_frame(PowerSlider& sl, ShipInst& me, const SliderGeom& g, bool held, bool can_set);   // 0x50bb90 + 0x50ca90
    // dragging in the viewer 0x467120: pressed 0x60268c, dragging 0x60270c, state 0x6026cc (3 rest, 5 drag start, 6 dragging; 0x466970 sets 0/0/3),
    // last mouse 0x6026d4/0x602754, momentum 0x6026c8/0x6026d0, its time 0x602698
    struct ViewerDrag { bool pressed = false, dragging = false, click = false; int state = 3, lx = 0, ly = 0, mom_x = 0, mom_y = 0; uint32_t mom_t = 0; game::ViewerAnim anim;
                        std::vector<int8_t> tint; uint32_t tint_t = 0; };   // tint level per list entry (viewer_tint), time 0x602708
    // clips: partial animations of the list (camera flight, states 0–4, 7–9), radius/dist: distance 0x60269c = radius · *dist
    bool viewer_drag(ViewerDrag& d, int x, int y, int w, int h, bool held, bool tick, render::Mat3& rot, int& rate_x, int& rate_y,
                     const std::function<bool(int, int)>& pick = {}, const std::vector<game::ViewerClip*>* clips = nullptr, double radius = 1,
                     double* dist = nullptr) const;   // true: dragging starts (deselect); pick: click hit test
    bool viewer_pick(const ShipInst& sh, const std::vector<std::string>& list, double dist, int w, int h, const render::Mat3& rot, int rx, int ry,
                     game::ViewerAnim& anim);   // click into the model 0x467390–0x46752f; false = state 5, otherwise anim.sel = list index
    void viewer_tint(ViewerDrag& d, int state, const ShipInst& sh, const std::vector<std::string>& list) const;   // zone colours 0x466ce0/0x468050; state: before viewer_drag
    std::vector<game::ViewerClip*> viewer_clips(const ShipInst& sh, const std::vector<std::string>& list);   // res+0x20 per list entry
    static double viewer_radius(const ShipInst& sh);   // radius [+0x30] as render_ship_preview
    mutable std::map<std::string, game::ViewerClip> viewer_clip_cache_;   // "<id>/<resource>" → partial animation (empty = no file)
    struct EngUi {
        bool dc = false;                   // false: power view (0x40c410), true: damage control (0x40e600), byte 0x5d077c
        std::string sel;                   // chosen resource (lower case), empty = none (0x5d902c = −1)
        int pending = -1;                  // pending row 0x61a9d4 (row click 0x40fe70, hit in the model 0x40d339)
        int lit = -1;                      // power view: glowing row button (0x55ab70 on [0x5d9090][i])
        int drag = -1;                     // pressed slider of damage control (row), widget 0x50ca90
        int dc_zone = 0, dc_grab = 0;      // zone at the press (3 before the handle, 5 handle, 4 behind it), grab offset (0x50d170)
        uint32_t dc_press = 0, dc_poll = 0;   // time of the press and of the last poll (at most every 33 ms)
        std::map<std::string, bool> locked;   // locks 0x61b230
        bool emergency = false;            // emergency power 0x5d9034
        uint32_t t0 = 0;
        int gauge[2] = {0, 0};             // fill level of the bars total power/efficiency (object 0x50aec0 +0x30)
        PowerSlider sl;                    // system allocation (0x40d120)
        bool held = false;
        int pressed = -1;                  // held push button (id as in the original: 0x51–0x55, 99), shows image A (+0x40) until release
        std::string trans_anim;            // transporter animation running (0x5ba6e0), tr_eng02/tr_dam02, start trans_t0
        uint32_t trans_t0 = 0;
        render::Mat3 view_rot = kViewerRot; uint32_t view_tick = 0; int rate_x = 0, rate_y = 0; ViewerDrag drag_view; double dist = 1.75;   // viewer 0x40d2ba → 0x467120
    };
    EngUi eng_ui_;
    void eng_tick();
    // scroll bar 0x50c050 (library, log): polls the mouse button itself every frame (press 0x50cf80, held 0x50d020, release 0x50d140)
    struct ScrollBar {
        bool held = false, down = false;            // button held (poll per frame), press detected (+0x8c)
        int zone = 0, pressed = 0, grab = 0;        // zone at the press (+0x90): 1 arrow up, 2 down, 3/4 track above/below it, 5 handle; pressed arrow (+0x94/+0x98), grab offset (+0x60)
        uint32_t poll = 0, press = 0;               // last poll (+0x84), time of the press (+0x88)
    };
    // dimensions: column x, width w, arrow up (x, up_y), arrow down (x, down_y), arrow height arrow_h, track (track_y, track_h), handle knob × knob
    struct ScrollBarRect { int x, w, up_y, down_y, arrow_h, track_y, track_h, knob; };
    void scroll_bar_tick(ScrollBar& b, const ScrollBarRect& r, int& value, int rows, int max);
    struct LibTopic { std::string name, type, data, text; std::vector<std::string> cross; bool ok = false; };
    struct LibUi {
        std::vector<std::pair<std::string, std::string>> index;   // name → file (INDEXG.DBI), alphabetical (stricmp)
        int sel = -1, scroll = 0, cross_scroll = 0;
        LibTopic topic;
        uint32_t t0 = 0;
        bool opened = false;
        std::vector<std::string> cross_names;       // cross reference list (0x43e780, new only on a selection from the main list)
        int cross_sel = -1;                         // chosen cross reference (0x5f9df4), red
        bool last_cross = false;                    // the last display came from the cross reference list (main list +0x7c)                        // a topic was loaded (0x43e230 redraws the fields; before that the raw areas of the setup)
        ScrollBar bar;                              // scroll bar 0x5c3990
        std::unique_ptr<ShipInst> ship;             // preview ship 0x5c398c (topic "ship", 0x515010)
        render::Mat3 view_rot = kViewerRot;         // position of the viewer 0x466db0, turn values 24/6 (0x466fa0)
        uint32_t view_tick = 0;
    };
    LibUi lib_ui_;
    void lib_load_index();
    void lib_open(const std::string& name, int cross_index = -1);   // 0x43e230; cross_index ≥ 0: from the cross reference list (source 1)
    void lib_draw(formats::Rgba& img) const;
    void lib_mouse(int x, int y, bool down, int button);
    void lib_key(int scancode);
    void lib_tick();
    void lib_wheel(int notches);       // port addition mouse wheel

    // short range map (0x538630 with callback 0x53c4c0) for Helm and Science; local_map.cpp
    static constexpr uint32_t kWidgetRepeatMs = 0xfa + 1;   // held button: the mouse layer reports a press again after > 250 ms (0x5539d1)
    struct LocalMap { MapView view; double size = 10000; int step = 2, pad = -1; double zoom = 0.05; uint32_t repeat = 0; bool system = false; bool own_ship = true; int body = -1; bool course = false; std::array<float, 3> course_a{}, course_b{}; int course_body = -1;
                      bool drag = false, picking = false; int drag_x = 0, drag_y = 0; uint32_t press_ms = 0; };   // body: chosen record [0x607004]; course: course line 0x539dc0 (ends without body position, course_body: record for +position)   // system: mask bit 4 (0x539390), own_ship: ship is in the map cell (0x539405)   // size: mask & 8 → 50000, otherwise 10000 (0x53c7ec)
    void local_map_reset(LocalMap& m) const;
    bool local_map_mouse(LocalMap& m, int x, int y, bool down) const;   // mouse loop 0x539640; true: choice (callback with 2)
    void local_map_set_size(LocalMap& m, double size) const;
    void local_map_pad(LocalMap& m, int pad, bool down) const;
    void local_map_hold(LocalMap& m) const;
    void draw_local_map(formats::Rgba& img, const LocalMap& m, int viewer, int selected, const data::StarSystem* sys = nullptr) const;   // sys: system view
    int pick_local_map(const LocalMap& m, int viewer, int x, int y, const data::StarSystem* sys = nullptr) const;   // system view: record index
    std::string ship_label(const ShipInst& viewer, const ShipInst& t) const;   // 0x502ad0
    struct SciUi { std::string sel; int msg = -1; uint32_t msg_until = 0; LocalMap map{MapView(19, 120, 221, 154)};   // sel: chosen resource of the target, msg: SDB message in the message field
                   render::Mat3 view_rot = kViewerRot; uint32_t view_tick = 0; int rate_x = 0, rate_y = 0;   // viewer of the target picture: turn rates 0x6026e4/0x602744
                   int step = 2, pad = -1, shown = -2; uint32_t repeat = 0; double zoom = 0.05, dist = 1.75; game::Typewriter tw;
                   int probe = -1, probe_first = -1, observer = -1; bool held = false; ViewerDrag drag; };   // probe choice 0x6033fc, first probe 0x6033f4, observer 0x6033f8 (−1 = player ship, 0x507869)   // model pads 0x53de00: step 0x5d0790, zoom 0x5d0794, distance 0x60269c / radius
    void sci_system_size();
    int sci_observer() const;            // [0x6033f8]
    void sci_probe_cycle(bool next);     // 0x509450
    void sci_tick();
    template <class Ui> void model_pad(Ui& u, int i);   // 0x53de00, Science and Helm (kind 1)
    SciUi sci_ui_;
    int sci_level(const ShipInst& viewer, const ShipInst& target) const;   // recognition level 1…11
    void sci_draw(formats::Rgba& img) const;
    int sci_range() const;   // latched range button 0 SYST., 1 SHORT, 2 LONG
    void sci_message(formats::Rgba& img) const;   // message 0x50a3e0 in the data field
    void sci_mouse(int x, int y, bool down, int button);
    // power slider 0x50bda0 (scroll bar 0x50c050, vertical, reversed): value = maximum allocation − allocation
    struct HelmUi { bool map = false; std::string sel; uint32_t warn_until = 0; std::array<PowerSlider, 2> sl{}; bool held = false, ready = false; LocalMap lm{MapView(262, 131, 178, 181)};
                   int lock = 1, shown = -1; uint32_t lock_t0 = 0; bool built = false;
                   render::Mat3 view_rot = kViewerRot; uint32_t view_tick = 0; int rate_x = 0, rate_y = 0; double dist = 1.75; ViewerDrag drag;
                   int step = 2, pad = -1; uint32_t repeat = 0; double zoom = 0.05; int map_sel = -1;
                   int list_n = 0, list_clear_h = 0; };   // list_n: rows of the standing list, list_clear_h: height of the area cleared on removal   // map_sel: selection of the map [0x606fd4] (label)   // viewer 0x414a45 → 0x467120   // kind 2 = target map, kind 1 = subsystem view; lock = state 0x5f6f84 (1 sighted, 2 acquiring, 3 acquired), built = list stands (0x5f6f34)
    void helm_lock_done(ShipInst& me);   // 0x4145c0: state 3, subtarget = chosen root resource (0x5290e0 kind 1)
    HelmUi helm_ui_;
    std::vector<std::string> helm_systems(const ShipInst& target) const;   // list 0x52d060 (default) filtered to existing resources
    void helm_draw(formats::Rgba& img) const;
    void helm_mouse(int x, int y, bool down, int button);
    void helm_tick();
    std::vector<std::string> history_log_;   // Captain's log (History.c): wrapped lines, oldest first, in memory only
    int hist_scroll_ = 0;                    // first line shown
    int hist_down_ = 0;                      // pressed button: 1 PREVIOUS, 2 CLEAR LOG
    ScrollBar hist_bar_;                     // scroll bar 0x5d8e4c
    void hist_tick();
    void hist_wheel(int notches);      // port addition mouse wheel
    void hist_draw(formats::Rgba& img) const;
    void hist_mouse(int x, int y, bool down, int button);
    struct EngRow { std::string key, label; };
    std::vector<EngRow> eng_rows(const ShipInst& sh, bool dc, bool children = false) const;    // filter 0x40c350 (power) / 0x40e590 (damage)
    std::vector<game::DcSlot> eng_slots(const ShipInst& sh, const std::vector<EngRow>& rows) const;
    void eng_draw(formats::Rgba& img) const;
    void eng_mouse(int x, int y, bool down, int button);
    void eng_dc_slider();   // slider of damage control per frame (widget 0x50ca90)
    void eng_key(int scancode);
    void eng_set_slider(size_t row, double position);
    void dc_set(const std::string& key, double position);    // 0x40df10, also for subresources outside the DC list
    void eng_toggle(const std::string& key);
    void eng_transporter(bool dc);                         // button ActTrans 0x40ffc0 → 0x4102e0
    void eng_transporter_use(ShipInst& sh, bool dc);       // callback 0x410000 (power) / 0x410180 (damage control)
    bool start_station(Station s);
    void end_station();
    void close_view();            // close the open station or navigation (0x53d640)
    bool player_view_open() const; // player ship +0x1cc & 0x4000 (0x5241e0)
    void death_hooks(int v);      // hook list 0x603b28 (0x510260)
    void station_draw(formats::Rgba& img) const;
    void station_mouse(int x, int y, bool down, int button);
    void station_move(int x, int y);
    void station_key(const InputEvent& e, bool down);
    void station_tick();
    void station_wheel(int notches);   // port addition mouse wheel: list under the mouse
    int draw_wrapped(formats::Rgba& img, int font, int x, int y, int w, int align, const std::string& txt, formats::Rgb c, bool shrink = false, bool opaque = false, int gap = 0) const;   // gap: line spacing above the font height   // text field like 0x544560, returns: next y
    void blit_rgba(formats::Rgba& img, const formats::Rgba* src, int sx, int sy, int w, int h, int dx, int dy) const;
    void fill_rect(formats::Rgba& img, int x, int y, int w, int h, formats::Rgb c) const;
    formats::Rgba render_ship_preview(const ShipInst& sh, int w, int h, const render::Mat3& rot = kViewerRot, double dist = 1.75, const std::vector<std::string>* tint = nullptr,
                                      const std::array<float, 3>* pos = nullptr, const std::vector<int8_t>* levels = nullptr, const formats::Rgb* clear = nullptr,
                                      std::vector<render::OutlineEdge>* edges = nullptr) const;   // edges: collect edges instead of drawing; pos: own camera position (partial animation, flight), levels: tint levels from viewer_tint, clear: base colour (otherwise black)   // 3D preview (viewer 0x466db0)
    // edge image (tint) at (x, y): as pixels or, if the alternative display knows TextRun::kWire, only the background and the edges
    void draw_ship_outline(formats::Rgba& img, int x, int y, const ShipInst& sh, int w, int h, const render::Mat3& rot, double dist, const std::vector<std::string>& tint,
                           const std::array<float, 3>* pos, const std::vector<int8_t>* levels = nullptr, const formats::Rgb* clear = nullptr) const;
    void comm_draw(formats::Rgba& img) const;
    void comm_mouse(int x, int y, bool down, int button);
    void comm_wheel(int notches);      // port addition mouse wheel: mission objectives entry by entry
    void comm_tick();
    void comm_call();                       // HAIL: gate 0x51c270, script handler "comm"
    std::vector<int> comm_list() const;     // hail list of the player ship (valid handles)
    std::string comm_label(int handle) const;
public:
    Station station() const { return station_; }
    bool station_active() const { return station_ != Station::None; }
    bool debug_open_station(int s) { return start_station(static_cast<Station>(s)); }   // 1 = Comm, 2 = Engineering, 3 = Helm, 4 = Science, 5 = Library, 6 = History
    const std::string& debug_pointer() const { return pointer_mdf_; }   // tests: current pointer file
    void debug_set_pointer(const std::string& mdf) { set_pointer(mdf, 0); }
    int debug_pointer_frame() const { return pointer_frame_; }
    int debug_helm_slider(int k) const { return helm_ui_.sl[size_t(k)].value; }   // tests: value of the Helm slider (0 primary, 1 secondary)
    formats::Rgb debug_pal(int i) const { return pal_[size_t(i)]; }   // tests: active palette entry
    formats::Rgb debug_hud_rgb(int r5, int g5, int b5) const { return hud_rgb(r5, g5, b5); }   // tests: colour through table 0
    int debug_helm_list_clear() const { return helm_ui_.list_clear_h; }   // tests: height of the area cleared when the list is removed
    bool debug_helm_map() const { return helm_ui_.map; }                 // tests: Helm shows the target map
    const std::array<double, 9>& debug_helm_lm_matrix() const { return helm_ui_.lm.view.matrix(); }   // tests: camera of the target map
    int debug_helm_map_sel() const { return helm_ui_.map_sel; }          // tests: selection of the target map [0x606fd4]
    const formats::Rgba* debug_gfx_fit(const std::string& n, int w, int h, bool tr, int sx = 0, int sy = 0, int sw = 0, int sh = 0) const { return gfx_fit(n, w, h, tr, sx, sy, sw, sh); }
    const formats::Rgba* debug_anim_frame(const std::string& n, uint32_t t, bool opaque) const { return anim_frame(n, t, opaque); }
    int debug_comm_selected() const { return comm_ui_.sel; }
    CommGoals debug_comm_goals() const { return comm_goals(); }
    std::string debug_comm_label(int h) const { return comm_label(h); }
    int debug_radar_display() const { return radar_display_; }
    double debug_repair_ms_row(size_t i) const { const auto r = eng_rows(ships_[size_t(player_)], true); return i < r.size() ? res_repair_ms(ships_[size_t(player_)], r[i].key) : 0.0; }
    size_t debug_history_size() const { return history_log_.size(); }
    std::string debug_active_screen() const { return active_screen(); }
    size_t debug_library_entries() const { return lib_ui_.index.size(); }
    int debug_library_scroll() const { return lib_ui_.scroll; }
    int debug_history_scroll() const { return hist_scroll_; }
    void debug_library_select(const std::string& name) { lib_open(name); }
    const std::string& debug_library_topic() const { return lib_ui_.topic.name; }
    const std::vector<std::string>& debug_library_cross() const { return lib_ui_.topic.cross; }
    const std::vector<std::string>& debug_library_cross_list() const { return lib_ui_.cross_names; }
    int debug_library_sel() const { return lib_ui_.sel; }
    int debug_library_cross_sel() const { return lib_ui_.cross_sel; }
    const ShipInst* debug_library_ship() const { return lib_ui_.ship.get(); }
    const render::Mat3& debug_library_view() const { return lib_ui_.view_rot; }
    const render::Mat3& debug_science_view() const { return sci_ui_.view_rot; }
    double debug_science_dist() const { return sci_ui_.dist; }
    const std::string& debug_science_sel() const { return sci_ui_.sel; }
    void debug_set_subtitles(bool on) { if (on) opts_.sound_flags &= ~2u; else opts_.sound_flags |= 2u; }
    const MainMenu* debug_menu() const { return menu_.get(); }
    bool debug_joy_on() const { return joy_on_; }
    int debug_joy_calib_step() const { return joy_calib_.step; }
    std::pair<int, int> debug_joy_cursor() const { return {joy_calib_.cx, joy_calib_.cy}; }
    void debug_set_history(int h) { history_ = h; dialogs_enabled_ = h != -1; }   // tests: like op_history (−1 = dialog system off)
    int debug_history() const { return history_; }
    const GameOptions& options() const { return opts_; }
    int debug_soundplay(const std::string& name) { return sound_slot_play(name); }
    void debug_sounddelete(int h) { sound_slot_delete(h); }
    void debug_sim_start() { sim_start(); }
    void debug_sim_stop() { sim_stop(); }
    void debug_set_space_mission(int n) { space_mission_num_ = n; }   // tests: like setspacemissionnum ([0x5c52b0])
    void debug_set_speech(bool on) { if (on) opts_.sound_flags &= ~4u; else opts_.sound_flags |= 4u; }
    bool debug_eng_dc() const { return eng_ui_.dc; }
    const std::string& debug_eng_sel() const { return eng_ui_.sel; }
    const ViewerDrag& debug_eng_view() const { return eng_ui_.drag_view; }
    const ViewerDrag& debug_helm_view() const { return helm_ui_.drag; }
    const std::string& debug_helm_sel() const { return helm_ui_.sel; }
    int debug_helm_lock() const { return helm_ui_.lock; }
    double debug_helm_dist() const { return helm_ui_.dist; }   // tests: camera distance / radius of Helm   // tests: viewer state of Engineering
    DcValue debug_dc_value(const std::string& key) const { return dc_value(key); }
    int debug_eng_slider() const { return eng_ui_.sl.value; }   // tests: value of the system allocation slider
    int debug_eng_slider_res() const { return eng_ui_.sl.res; }
    const std::optional<ColorFade>& debug_color_fade() const { return color_fade_; }
    float debug_brightness() const { return brightness(now_); }   // brightness fade fadein/fadeout and end of the log scene, 0..1
    const SubMenu* debug_submenu() const { return submenu_ ? &*submenu_ : nullptr; }
    std::string resource_display_name(const std::string& name);   // 0x44f150: system name → German text (SDB 499 + index)
    void debug_eng_click(int x, int y) { station_mouse(x, y, true, 1); station_mouse(x, y, false, 1); }
    int debug_eng_dc_handle_x(size_t row) const;   // left edge of the handle of the DC row, −1 without a row
private:
    void start_navigation();
    void finish_navigation();
    void nav_mouse(int x, int y, bool down);
    void nav_press(int button);
    void nav_tick();
    void draw_nav_galaxy(formats::Rgba& img) const;
    const data::StarSystem* nav_cell_system() const;
    mutable data::StarSystem nav_generated_; mutable int32_t nav_generated_hash_ = -1;   // system created last (only depends on the cell value)
    LocalMap nav_system_map(const data::StarSystem*& sys) const;   // system view mode 4 (0x539390, course line 0x539dc0)
    // markers of the map widget 0x53a2e0 (cursor, ship, course target, wall squares, auxiliary and course line); line = line routine 0x587e90
    using NavLine = std::function<void(double, double, double, double, double, double, formats::Rgb)>;
    // depth: camera z of the lines and points per pixel of the map (kMap); line writes into it (course, auxiliary lines), the models test against it
    void draw_nav_markers(formats::Rgba& img, const NavLine& line, std::vector<float>& depth, std::vector<uint32_t>& zi, const std::function<void()>& lines_done) const;   // lines_done: after the lines, before the models
    const formats::Lwo& nav_model(const std::string& name) const;
    void draw_nav(formats::Rgba& img) const;
public:
    bool nav_active() const { return bool(nav_); }
    NavStation* nav() { return nav_.get(); }
    double warp_factor() const { return warp_factor_; }
private:
    double warp_factor_ = 5.0;                 // warp factor chosen last in the navigation (the duration of the jump is not yet implemented)
    // main menu overlay (menu_overlay.cpp)
    std::unique_ptr<MainMenu> menu_;
    script::Script* menu_owner_ = nullptr;
    std::string save_dir_;
    script::Script* exit_cb_script_ = nullptr;   // setexitmissioncallback (FUN_004347c0): script and procedure of the lift "ExitMission"
    Handler alert_handler_, media_cb_;                        // shipalerthandler (level 1 red, 2 yellow, 3 green), setdiamediacallback (media name)
    std::deque<std::string> media_events_;                    // ended media whose callback is still pending
    // op_history(x) (0x40abc0): history value 0x5d8e6c = x (default 0); dialog system 0x5ba468 (default 1) = (x != −1). If it is off (−1), messages and
    // choice trees are skipped (media callback at once) and the queue is emptied (0x40a910 → 0x40a870). The queue only plays with history ≠ 0 (0x40a9f0).
    bool dialogs_enabled_ = true;
    int history_ = 0;
    std::set<std::string> libraries_;                          // createlib/deletelib (Library.c: table of named libraries)
    struct StatusBar { bool on = false; formats::Indexed bar, back; int x = 0, y = 0; } status_bar_;   // setstatusbar/updatestatusbar (Widget.c)
    void draw_status_bar(double fraction);
    std::string say_title_;                                    // saysettitle (0x406e50: copy in 0x5d8e44; stored per node in field +0)
    int font_id_ = 0;                                          // setfont (0x542430 → 0x550840: choose font, the number lies in a range of the font table)
    struct ResView { double health = 1.0; bool on = true, online = true, destroyed = false; };
    ResView res_view(const ShipInst& sh, const std::string& name) const;   // state of a resource: shields/hull from the combat model, otherwise from ShipInst::res
    void res_set_health(ShipInst& sh, const std::string& name, double health);
    void res_restore(ShipInst& sh, int r);                  // 0x511a70: restore, possibly end the disabling (0x52b020)
    void res_repair(ShipInst& sh, int r, double delta);     // 0x51d200: change health, restore if needed and switch on silently
    void tick_repairs();                                   // repair tick of all ships (event list ship+0x37c, every 500 ms)
    double res_repair_ms(const ShipInst& sh, const std::string& lname) const;   // current repair time of the resource (DC slider or .SHP, at least 500)
    bool res_repairable(const ShipInst& sh, const data::Resource& rd) const;     // has a repair callback itself or through the parent resource
    void apply_alert(ShipInst& sh, int level);             // change of level (0x52b3c0 → 0x52b4d0): switch the resources of the alert lists
    bool power_engage(ShipInst& sh, int r, int cb = 0);    // 0x510fc0: switch on (lock of the level, parent resource, activation time; cb as PowerTimer)
    void power_callback(ShipInst& sh, int cb);              // callback after activation (0x5114d2, 0x511a49)
    bool res_quiet_ = false;                                // [0x61a9f4]: no messages (0x510bc0), activation without a timer (0x51133e)
    bool space_switch_ = false;                             // [0x5cd770]: space colour set (spacesetcolor → 0x538050 → 0x52d080)
    uint16_t space_rgb5_ = 0;   // script colour for the RGB picture buffer (0 = black/off)
    void cloak_ship(ShipInst& sh);                          // 0x51e710: order cloaking (switch on resource "Cloak", callback 0x51e740)
    void cloak_begin(ShipInst& sh);                         // 0x51e740: begin fading out if useCloak 0x51c740 permits the use
    void uncloak_ship(ShipInst& sh);                        // 0x51e810: order to decloak
    void cloak_complete(ShipInst& sh);                      // 0x51e8b0: fully cloaked (end of the fade out, loadship2 flag 4)
    void cloak_weapons(ShipInst& sh, bool on);              // 0x51c6f0 (on) / 0x51c6a0 (off): silently primary and secondary weapon and shields
    void set_disable_mode(int handle, bool on);             // 0x52ca50: disable mode ship+0x137 bit 8, in the net message 0x1f
    void set_aim(int handle, bool photon, bool on);         // 0x52cb10 / 0x52cb40: targeting mode ship+0x137 or +0x16b bit 0x10, message 0x23
    void play_cloak_sound(const ShipInst& sh, const char* name);   // 0x51e7d0: cloak sound on the handle ship+0x1b0
    void play_warp_sound(const ShipInst& sh, const char* name);    // 0x53f390: warp sound in the ship sound slot +0x1b8 (channel warp<ship>)
    void step_cloak(ShipInst& sh);                          // 0x51f3f9 in 0x51ed10: opacity per frame, end 0x51e8b0 / 0x51e900
    void power_disengage(ShipInst& sh, int r);             // 0x510e60: switch off (message 7, discard the running activation)
    void set_space_color(int r, int g, int b);   // 0x422700 → 0x538050: levels 0–31
    void set_space_switch(bool on);                        // 0x52d080: switch 0x5cd770, shields of all ships off (flag 8) or on again
    bool res_act(ShipInst& sh, int r, bool on);              // callback act… (res+0x6c, table 0x5cd8b8): true = refuses
    game::ActFn act_fn(ShipInst& sh) { return [this, &sh](int r, bool on) { return res_act(sh, r, on); }; }
    void tick_power_timers();                              // 0x5116d0: run the expired activations of all ships
    void step_life_support(int ship);                      // 0x51ed80/0x51eebf: death of the crew or life support timer in the ship tick
    void life_support_event(ShipInst& sh, int kind);       // 0x51dcb0: message 17…21 and next stage
    bool request_alert(int ship, int level);               // operation (0x52b520): first the script handler (0x432820), then apply_alert
    bool res_usable(ShipInst& sh, const std::string& lname);   // switched on? otherwise message "cannot be used" (event kind 14–16)
    uint32_t repair_next_ = 0;
    // pause of the event list [0x5baaa4] (0x410920): on subtracts "now" from every due time, new entries (0x4107e3) get only the duration,
    // off adds "now" again. Port: due times during the pause from the start of the pause, at the end shift by the length of the pause (Engine::update)
    bool ev_paused_ = false;
    uint32_t ev_pause_at_ = 0;
    uint32_t ev_due(uint32_t ms) const { return (ev_paused_ ? ev_pause_at_ : now_) + ms; }
    void sync_ev_pause();   // 0x440cf0(1)/(0): pause on/off including shifting all event/script timers
    // event list and script timers do not run: in the pause, or in the message window (without shifting, what is due comes afterwards all
    // at once). Assumption: 0x40b7cd → 0x5430e0 → 0x550cc0 statically also calls the callback list with the picture body 0x444ea0; not
    // settled by measurement. There are windows only with history 0 (0x40b74f).
    bool ev_halted() const { return ev_paused_ || (dialog_.active && dialog_.say && !dialog_.body_runs); }
    std::string media_deferred_;   // [0x5d8f60]: end of sound in the pause (0x40940a, one slot, overwritten), made up for in 0x40a9f0 (0x40aa2d)
    void step_planet_proximity();
    void step_ship_collisions();                  // 0x445460, part ship against ship
    bool ship_collision(int a, int b);            // 0x52b7a0
    struct CollisionHit { int result = -1; float t = 0; };   // 1 hull, 2 shield, < 0 no hit
    CollisionHit ship_ray_hit(int victim, int attacker, const std::array<float, 3>& o, const std::array<float, 3>& d, float len, bool model_only,
                              int damage, double eff, uint8_t bonus, game::WeaponKind kind, game::HitMode mode);   // 0x46ef40
    // radius of a celestial body (+0x6c → +0x30): model of the object whose .OBJ name matches the designation from the .SYS
    // ("planet 10" → objects/pl10, 0x4682f0), radius as for a ship (0x57c430). 0 = no model (belt, unknown).
    double body_model_radius(const data::Body& b);
    const formats::Lwo& body_mesh(const data::Body& b);   // the same model that 0x534efc loads for the display
    formats::Lwo object_model(const std::string& label, std::string* dir, std::string* type_out = nullptr, std::vector<ShipInst::AnimClip>* anims_out = nullptr);
    std::map<std::string, formats::Lwo> body_mesh_cache_;
    // haze/corona (ring crna, 0x535175/0x535484) per body name in the player's system; tick 0x468420
    mutable std::map<std::string, game::CoronaState> coronas_;  std::string corona_system_;   // mutable: in the original aligning the rings belongs to the picture (0x468420)
    uint32_t orbit_stardate_ = 0;   // stardate of the last orbit position (orbit controller +0x2c, 0x483673)
    const formats::Lwo& corona_mesh();
    const formats::Lwo& galaxy_mesh(const std::string& folder);   // by directory: the display names are not unique
    void step_coronas(const std::string& system);
    std::map<std::string, double> body_radius_cache_;   // Ship.c 0x52c5xx: warnings at 2.5·r / 2·r, crash at 1.5·r (planet) or r
    ShipInst::Msg planet_warn_[2];  game::BodyProximity prox_; std::string prox_system_; int rumble_ship_ = -1;   // rumble_ship_: ship with an occupied sound slot +0x1c0 (rumble.sfx)   // ship+0x2b0/+0x2b4 of the player (0x52c550)   // shipsetstrings: "Getting too close" / "Too close to planet"
    void res_event(ShipInst& sh, const std::string& name, int kind);   // 0x510bc0: crew message for a resource event
    // ship messages (list 0x6035d4): entry 0x510d30, priority = kind (0x510dd0) + res+0xa0 or + 100 without a resource, expiry + 1000 ms
    struct ShipMsg { int ship = -1, res = -1, kind = 0, prio = 0; uint32_t expire = 0; ShipInst::Msg m; };
    std::vector<ShipMsg> ship_msgs_;
    struct ShipMsgCur { bool on = false; int prio = 0; uint32_t gen = 0; } ship_msg_cur_;   // [0x6035dc]: message being spoken right now
    void ship_msg_add(int ship, int r, int kind, const ShipInst::Msg& m);   // 0x510c80 (with duplicate check 0x510df0)
    void tick_ship_msgs();                                                  // 0x522940: per frame after the ship tick (0x522930)
    int res_gate_state(const ShipInst& sh, const std::string& lname) const;   // use gate 0x51c270 (state 0x51c470): 0 usable, 1 off, 5 destroyed, 8 activation running
    void res_gate_reject(ShipInst& sh, const std::string& lname, int st);    // 0x51c270, state > 0: message, for 1/5 the error callback
    void res_fail_callback(ShipInst& sh, const std::string& lname, int code); // 0x51c1c0: call the procedure from shipresourcefail
    bool warp_them(ShipInst& sh);   // 0x5401f0 warpThem: silently switch warp on, doWarp, then warp off; true = jump
    bool do_warp(ShipInst& sh, int w);   // 0x540510 doWarp: energy for the jump, useWarp (gate + script handler)
    // warp sequence of the player from the key on (0x53f790 … 0x540010), phases by the timers/plans of the original:
    // Delay = 750 ms timer → 0x53f980, Turn = TurnToClear (0x4dada0), Out = RWarpOut (3000 ms), Finish = 1000 ms timer 0x53faf0 → 0x53fb80
    struct WarpSeq {
        enum Phase { None, Delay, Turn, Out, Finish, In, Arrival, AfterWarpSuccess } phase = None;
        uint32_t t0 = 0;              // start of the phase (engine clock; original 0x5520a0)
        uint32_t turn_ms = 0;         // TurnToClear duration = ftol((ActivateTime · 0.001 − 0.75) · 1000)
        std::string target;           // ship+0x460
        bool out_started = false;     // RWarpOut: first step (state 4) has run
        game::Vec3 out_start{0, 0, 0}; // RWarpOut plan +0x2c: starting position
        double out_u = 0.0;           // RWarpOut plan +0x44: speed z at the first step
        game::Vec3 in_target{0, 0, 0}; // WarpInPlan: target = end position +0x490 (0x53fee0)
        game::WarpInState in{};       // RWarpIn2 0x4dcbb0
        int cam = -1;                 // 0x5400a0: view = external camera, until 0x53fee0 (warp entry) or abort 0x540376
        std::weak_ptr<script::Script::SyncFrame> pending_handler{};
        int tow = -1;
        std::array<float, 3> tow_offset{};
        bool immediate = false;       // edx of 0x53f790: 1 = warp2 (0x540880), 0x53f980 at once, TurnToClear 0 s, "warpent2"
    };
    std::map<int, WarpSeq> warp_seqs_;   // per ship (flag ship+0x1cc & 0x800000), sequence 0x53f790 … 0x540010
    bool keys_locked_ = false;        // [0x5c31f8] == 0 (0x43c000): held actions rest
    int call_warp_handler(const UseHandler& h, int ship, bool ret, int second = -1, std::weak_ptr<script::Script::SyncFrame>* pending = nullptr);   // 0x42f0c0 with ship handle (and second argument)
    void start_warp(int ship, const std::string& target, bool immediate);   // 0x53f790 from the target check on (edx = immediate)
    void lock_keys(bool on);          // 0x43c000; on release 0x55b3f0 empties the key table
    void step_warp(bool flight_runs); // phase change of the warp sequence per tick (all ships)
    void step_warp_ship(int ship, bool flight_runs, bool direct = false);   // direct: 0x53f980 from 0x53f841 instead of a timer
    bool warp_path_clear(const ShipInst& sh, const game::Vec3& dir);   // 0x4daba0: nothing in front of the ship in direction dir (ray test 0x4da7f0)
    bool step_warp_turn(int ship);
    void warp_complete(int h);   // 0x540010: callback at the end of the warp (net message, setwarpcomplete, camera follow off)
    bool step_warp_in(int ship);      // RWarpIn2 0x4dcbb0 per flight tick
    bool step_warp_out(int ship);             // RWarpOut 0x4db440 per flight tick            // TurnToClear movement 0x4db07e per flight tick (avoidance direction 0x4da980, RUpdateShipCoords mode 2)
    bool warp_running() const { return warp_running(player_); }
    bool warp_running(int ship) const { auto it = warp_seqs_.find(ship); return it != warp_seqs_.end() && it->second.phase != WarpSeq::None; }   // ship+0x1cc & 0x800000
    // ship+0x1cc & 0x8000000: set by warpThem (0x5401f0 → 0x540470 → 0x5404f0) at the transition TurnToClear → RWarpOut, cleared at the
    // change of system 0x53fbc0 (0x53fae0); in the port the phases Out and Finish. Foreign net ships: flag from 0x19 or the status report
    // (0x462430), in the port net_warp_flag_
    bool warp_jumping(int ship) const {
        if (net_warp_flag_.count(ship)) return true;
        auto it = warp_seqs_.find(ship);
        return it != warp_seqs_.end() && (it->second.phase == WarpSeq::Out || it->second.phase == WarpSeq::Finish);
    }
    std::set<int> net_warp_flag_;   // 0x462430: warp flag of foreign net ships (+0x1cc & 0x8000000)
    void net_set_warp_flag(int ship, bool on) { if (on) net_warp_flag_.insert(ship); else net_warp_flag_.erase(ship); }
    std::map<std::string, std::map<int, std::vector<ShipInst::Msg>>> res_msgs_;   // table for ship 0 (0x61aa04/0x61aa2c)
    script::Script* key_waiter_ = nullptr;   // waitevent: script waiting for the next key/mouse button
    std::vector<std::vector<std::string>> arrays_;   // arraynew/arrayadd/…: string lists (Slist.c)
    std::array<int, 2> team_handles_{-1, -1};          // [5c4920]/[5c4924]: team lists from menu 19 (queryengine createHandles), −1 at first
    std::array<std::string, 32> sound_slots_;                  // soundplay: table with 32 slots (0x5f7058), handle = slot number, −1 = full/error
    int sound_slot_play(std::string name);                     // 0x4243e0: first free slot, the suffix is dropped; full or sound missing: −1
    void sound_slot_delete(int h);                             // 0x424370: halt the sound, release the slot
    uint32_t sound_handle_ = 0;                               // soundplay: running number
    // docaptainslog scene (0x432ad0): view = external camera (0x525680) up to the end; loop 0x432d0d checks the distance ship–camera per frame
    struct LogbookScene {
        int cam = -1, ship = -1, iter = 0;
        float d1 = 1e8f, d2 = 1e8f;             // 0x432cfe/0x432d02: 1e8
        bool media = false, abort = false;       // medium present (0x40b560 ≠ −1); ESC/space (0x432d12/0x432d1b)
        bool window = false;                     // message window shown (otherwise only sound)
        int phase = 0;                           // 0 loop 0x432d0d, 1 wait for the end of the medium 0x432e2a, 2 fade out 0x432f1a, 3 fade in 0x432f8d
        uint32_t t0 = 0, limit = 0, media_until = 0, fade_t = 0;
        std::string script;                      // file of the mission script, lower case
        script::Script* waiter = nullptr;        // docaptainslog only returns at the end of the scene
    } logbook_;
    // An open dialog window halts the game (loop 0x40b6b0), that of the log scene does not (only shown, 0x40b570; loop 0x432d0d)
    bool dialog_modal() const { return dialog_.active && logbook_.cam < 0; }
    bool dialog_halts_sim() const { return dialog_modal() && !(dialog_.say && dialog_.body_runs); }   // picture body stands still (K77)
    mutable uint32_t script_rand_ = 1;                        // srand/op_random; the dust also draws while being painted (0x531dd0)
    mutable game::Starfield starfield_;                       // 0x603d84 (the picture advances phase/brightness)
    std::vector<std::string> star_backgrounds_;               // 0x4682b0: objects with "Type: background" (directory names)
    const std::vector<std::string>& star_backgrounds();
    void starfield_seed(const std::array<uint32_t, 9>& qss);  // 0x534de0: srand(nav_hash(qss)) + 0x5375f0
    void advance_stars(const render::Camera& cam) const;
    void draw_stars(formats::Rgba& img, const render::Camera& cam, render::TileUpdate* tiles = nullptr) const;   // 0x5324d0
    void deliver_media_events();
    void media_done(const std::string& name) { if (!name.empty()) media_events_.push_back(name); }
    // speech sound with handle: callback 0x4093e0 → 0x409450 only at the end of the sound (Wine/gdb 2026-11-18: DiaCallback for M01CO002 2.3 s after the start);
    // without sound or handle ([0x5ba478] = 0) at once. If the sound is cut off (cut_speech: 0x53ec60 → 0x530230 → 0x530ea0, at
    // 0x530ecc channel callback 0x53f060 (registered 0x53edaa) with status 1 → 0x53ec90 → 0x4093e0), the callback falls on the time of the cut.
    struct PendingMedia { std::string name; uint32_t at; };
    std::vector<PendingMedia> media_pending_;
    void media_done_after(const std::string& name, bool sound, uint32_t ms) { if (name.empty()) return; if (sound && speech_on() && ms) media_pending_.push_back({name, now_ + ms}); else media_done(name); }
    int exit_cb_proc_ = 0;
    std::map<std::string, bool> mission_avail_;   // setmissionavalible: script name (lower case) -> free (original: field flag [0x5fa248])
    int menu_list_for_ = -1;             // menu for which the list was filled
    std::array<int, 5> menu_proc_{};     // procedures: new/continue, load, name, special, save ([0x5fa28c])
    void load_palette_table(const std::string& name);
    void show_gfx(const std::string& name, bool mapped, const Window& w);
    void call_exit_mission();
    void start_menu(script::Script& s, int set, int start, int p_load, int p_name, int p_new, int p_other, int p_save);
    void finish_menu();
    void menu_key(const InputEvent& e);
    void menu_click(int x, int y);
    void menu_tick();
    void finish_save();
    void load_options();
    void load_keys();
    void save_keys() const;
    void cfg_update(const std::string& line);   // options.cfg: replace or append a key (0x4437f0)
    void net_options_write();                   // network page: tcpaddress / tcpport to options.cfg if changed
    // network lobby (menu 6, substates 2–7; port stage 2 over TCP/IP, netlobby.hpp)
    NetLobby net_lobby_;
    std::vector<NetScenario> net_scenarios();   // SCRIPTS/*.ndf (0x4582f0: "*.ndf"), name/text from <file><language>.SDB 0/1
    void net_lobby_tick();                      // per menu pass: start the lobby, poll, result to the menu
    // course of a game in the net (stage 3)
    NetGame net_game_;
    script::Script* net_sync_waiter_ = nullptr;  // waiting in netenabled (0x4654e0)
    bool net_escape_ = false;                    // ESC since the last synchronisation round (0x550cc0 in the synchronisation)
    std::array<std::pair<script::Script*, int>, 5> net_callbacks_{};   // 0x602418/0x60242c: 0 join, 1 script data, 2 host, 3 sign off, 4 end
    void net_game_tick();                       // per tick: fetch game lines, synchronisation
    void net_add_ship(const std::string& callsign, int handle);   // netaddship (0x4657b0)
    uint32_t net_state_sent_ = 0;               // [0x60158c]: last status report
    std::array<int, 17> net_silent_{};          // [0x601d6c + slot·4] of other slots: send cycles without a status report (0x4602f0, 0x461b28)
    int net_update_count_ = 0;                  // [0x60165c]: status reports since the last update packet 0x28 (0x460330)
    std::array<int, 17> net_res_rr_{};          // [0x601d6c + slot·4]: resource in turn per local slot (bits 0–7 index, 8–23 subresource)
    std::string net_state_line(int slot);       // fill message 0x0c for a local slot (0x45fe50)
    int net_register_robot(const std::string& name, const std::string& ship, bool ball);   // 0x465bb0 / 0x465d40
    void net_ticker_check();                    // 0x460060: the host signs off silent players (> 0x15e cycles)
    void net_heard_tractor(int slot, int to);   // 0x462190: attach (to ≠ slot) or release the tractor beam of a foreign slot
    std::string net_update_packet(int slot);    // 0x463ad0: alert, tractor beam target, cloak, disabling, warp flag, sector of a slot
    void net_apply_update(const std::vector<std::string>& f, size_t at);   // 0x462bb0: take over an update packet from field at
    void net_state_apply(const std::vector<std::string>& f);   // apply message 0x0c (0x461a00)
    void net_track_step(int handle);            // tick of a foreign ship with a net controller (0x4ad3d0)
    int net_slot_of_ship(int handle) const;     // 0x464130: slot of the ship, NetGame::kNoSlot = no player ship
    std::array<bool, 17> net_died_{};           // [0x601dfc + slot] bit 2: "i died" received (0x461cc0)
    bool net_may_destroy(int handle);           // 0x464510 (from 0x526020): the own ship reports 0x11, a foreign one only after its report
    std::array<bool, 17> net_part_lost_{};      // [0x601dfc + slot] bit 4: "GEOMETRY_LOSS" received (0x4620f0)
    bool net_may_blowup(int handle, const std::string& res);   // 0x4645e0 (from 0x529560): like net_may_destroy, message 0x16
    void net_alert_changed(int handle, int level);   // 0x464ab0 (end of 0x52b3c0): the own ship reports 0x13
    void net_warp_done(int handle, bool jumping = false);   // 0x464890: 0x19 with flag 1 at the start of the jump (0x5404f0), 0 at the end (0x540036), including the sector
    void net_system_changed(int handle);        // 0x4649d0 (end of 0x527e10): the own ship reports the new sector, 0x1a
    void net_probe(int handle, int target);     // 0x465120: player ship reports a probe at a player ship (0x24) or named (0x25)
    void net_close();                           // 0x463e30 (from simstop 0x4432e0): sign-off 0x0a to all, close the net
    void net_leave(int slot, bool forced);      // 0x4618d0 / 0x4619e0: sign off a slot, remove the ship, callback 3
    void net_callback(int type, const std::string& callsign);   // 0x465b30: script callback 0 join / 3 sign off with the call sign
    void net_late_joins();
    void net_handover();                        // player: the host has handed over (0x461de0 / 0x462070, K76)                      // host: 0x461090 in the running game (jip) – slot, START, message 6, callback 0
    void net_tractor(int handle, int target);   // 0x4647b0: the own ship reports a tractor beam on a player ship or released (−1), 0x17
    void net_own_event(int handle, int type, const std::string& fields);   // 0x4646f0/0x464b40/0x464bd0: the own ship reports cloak, disabling, targeting mode
    void net_script_data(const std::string& to, int team, const std::string& text);   // teama (0x41be60 → 0x465970/0x465a80)
    void net_toss(const std::string& text);     // callback 1 (nettossinfohandler) with the text (0x465b30)
    void net_fired(int ship, bool photon, int bank, const std::optional<game::Vec3>& dir);   // 0x464310/0x4644e0/0x464330: report a shot
    game::NetHit net_hit_mode(int victim) const;   // 0x464c70/0x464d50: report or discard hits on the player ship
    void net_report_hits(int victim, const game::DamageOutcome& out);   // zone hit 0x1b, damResShields 0x22
    std::string ship_class_name(const std::string& load_name);   // ALIAS.TXT (0x45f060), otherwise the loading name
    std::vector<std::pair<std::string, std::string>> ship_aliases() const;   // ALIAS.TXT: (load name, class name)
    std::vector<std::pair<std::string, std::string>> ship_alias_;
    bool ship_alias_loaded_ = false;
    void options_page_track();                   // leave/init of the settings pages 13–15: write according to the state on entering
    void options_write_audio();                  // 0x46bdb0
    void menu_pointer(int x, int y, bool down);
    struct OptionsSnapshot { int page = -1; float gamma = 0, info = 0, speed = 0; int subtitle = 0, speech = 0, music_vol = 0, efx_vol = 0; } opt_snap_;
    GameOptions opts_;
    std::unique_ptr<KeyBindings> keys_before_;   // state on entering the keyboard page (PREVIOUS)
    bool menu_mouse_down_ = false;
    // 3D preview of the page VIDEO (init 0x46c1a0, picture 0x46c870 → 0x467120): ship, camera, stars
    struct VideoStar { int x = 0, y = 0, vx = 0, vy = 0; uint8_t color = 0; };   // 0x602890 ff., 0x14 bytes each
    std::unique_ptr<ShipInst> video_ship_;
    std::array<VideoStar, 100> video_stars_{};
    render::Mat3 video_rot_{};
    render::Vec3 video_cam_{};
    double video_dist_ = 0;
    uint32_t video_tick_ = 0;
    bool video_on_ = false;
    void video_preview_init();
    void video_preview_frame();
    void draw_video_preview(formats::Rgba& img) const;
    // rand() of the C runtime (0x596f40, state [0x5d6bb0], never set by srand → start 1): s = s · 214013 + 2531011, (s >> 16) & 0x7fff
    uint32_t crt_seed_ = 1;
    int crt_rand() { crt_seed_ = crt_seed_ * 214013u + 2531011u; return int((crt_seed_ >> 16) & 0x7fff); }
    void window_created() { crt_rand(); crt_rand(); }   // 0x554590 (0x554691/0x55469e): two rand() per window
    // click sounds 0x44ccd0: 0 beepc (0x44ccb0, 12), 1 beeper (0x44cd60, 8), both slot 0x5fa4e0; 2 beepre (0x44cd80, 16), slot 0x5fa5e4
    uint32_t beep_busy_[2] = {0, 0};
    void ui_beep(int kind, bool audio_on);
    struct MenuButton { MenuRect rect; bool enabled; };
    std::optional<MenuButton> menu_button_at(int x, int y) const;   // simple button (0x545850) of the menu page under the pointer
    struct BeepPress { int kind = 0, index = -1; MenuRect rect{}; bool before = false, audio = false; } beep_press_;
    void menu_beep(int x, int y, bool down, bool after_click);
    mutable uint32_t caret_last_ = 0;   // text cursor: [0x6071d0] time of the last change, [0x607260] phase (0x540f79)
    mutable bool caret_phase_ = false;
    int menu_press_x_ = -1, menu_press_y_ = -1;   // place of the press, as long as the button is held
    // simple button (0x55a490, flags without bit 1): pressing in the area shows image A (+0x34, 0x55a67d), releasing B again (+0x30, 0x55a788)
    bool menu_pressed(const MenuRect& r) const { return menu_mouse_down_ && menu_press_x_ >= r.x && menu_press_x_ < r.x + r.w && menu_press_y_ >= r.y && menu_press_y_ < r.y + r.h; }
    int notice_seen_ = 0;
    uint32_t notice_since_ = 0;
    void menu_sync_list();                // fills the list of menu 2 on entering
    void draw_menu(formats::Rgba& img) const;
    void draw_key_page(formats::Rgba& img) const;
    void draw_help_page(formats::Rgba& img) const;   // action 34, 0x46dca0
    static constexpr MenuRect kHelpPrevious{275, 422, 90, 26 - 6};   // button PREVIOUS 0x545850 (0x46dca0), height 26 − 6
    void draw_round_button(formats::Rgba& img, const MenuRect& r, int idx, bool disabled, bool opaque = false) const;   // button image 0x44b0c0 / 0x446f80; opaque: button without flag 0x20
    void draw_credits(formats::Rgba& img) const;
    // attributes according to the marks of the line, continuing (start 0x405897–0x4058b8: font 0x65, white, left); align 0 left, 1 centre, 2 right (0x406580 ff.)
    struct CreditLine { int font = 101, r = 31, g = 31, b = 31, align = 0; std::string text; int hold = 0; };
    void draw_credit_text(formats::Rgba& img, const CreditLine& l, int x, int y, int w, int mode, std::string t) const;
    bool credits_finished() const;
public:
    int debug_credits_y() const { return credits_y_; }
    bool debug_credits_on() const { return credits_on_; }
    const std::vector<int>& debug_credits_order() const { return credits_order_; }
    uint32_t debug_crt_seed() const { return crt_seed_; }
    render::Vec3 debug_video_cam() const { return video_cam_; }
    static constexpr render::Mat3 kViewerRot{0, 0, -1, 0, 1, 0, 1, 0, 0};   // basis of the viewer 0x466970: Ry(−π/2), looking towards −x
    static void viewer_turn(render::Mat3& m, double a, double b);   // turning step 0x466eb0(a, b)
private:
    std::vector<CreditLine> credit_lines_;
    std::vector<std::string> credit_pics_;
    uint32_t credits_t0_ = 0, credits_end_ = 0;   // credits_end_: deadline from @hld ([+0x3c], 0 = none)
    // running state of the end credits (0x405780): working picture (cross fade 0x405f50), picture sequence, scroll position (0x405fb0)
    formats::Rgba credits_screen_;
    int credits_pic_ = 0;               // index of the current picture in credit_pics_ ([esp+0x28])
    int credits_pos_ = 0, credits_done_ = 0;   // cross fade: pixel position and number of copied pixels
    bool credits_hold_ = false;         // picture stands (holding time running)
    uint32_t credits_hold_until_ = 0;
    int credits_y_ = 0;                 // y of the first line ([+0x10])
    uint32_t credits_last_ = 0;         // time stamp of the scroll computation ([+0x38])
    void credits_frame(bool abort);
    int credits_song_ = 0, credits_base_ = 1;   // song sequence ([esp+0x2b8], base group [esp+0x24])
    uint32_t credits_music_at_ = 0;             // next change of music ([esp+0x2c])
    int credits_vol_ = -1, credits_vol_step_ = 0;   // fade out: current volume (−1 = none), step per pass
    std::vector<int> credits_order_;            // shuffled picture order (0x4067c0)
    uint32_t credits_pass_t_ = 0, credits_pass_acc_ = 0;   // pass clock (µs remainder)
    int credits_phase_ = 0;             // 0 pictures, 1 fade out (0x405d2c), 2 over
    bool credits_black_ = false;        // the target of the pass is black (deadline set, 0x405a8a)
    bool credits_abort_ = false;        // Escape in the end credits outside the menu
    bool credits_loaded_ = false;
    bool credits_on_ = false;                     // end credits outside the menu active
    script::Script* credits_script_ = nullptr;   // unk_818b (0x44e140): end credits from the script; the script waits until they end
    void credits_script_end();
    void load_credits();
};

} // namespace sfa::engine
