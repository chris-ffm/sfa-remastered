#pragma once
// Ship description (*.SHP, text): drive, power system, resources, stations, radar, AI conditions.
#include <array>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace sfa::data {

struct ShipDefError : std::runtime_error { using std::runtime_error::runtime_error; };

struct Generator { std::string name; int max_power = 0, max_connections = 0; std::string damage_func; };

struct Resource {
    std::string name;
    std::string parent;                      // "Name(parent)" -> parent, otherwise empty
    std::string activate, use, damage, repair;   // script names (act/use/dam/repair)
    int repair_ms = 0, power = 0;
    bool on = true;
    std::string animation;
};

struct Connection { bool permanent = false; int max_power = 0; std::string resource; };   // "*" = permanently connected

struct System {
    std::string name;
    int value = 0;                           // second field (100 in the original)
    std::string run_func, damage_func, repair_func;
    int repair_ms = 0;
    std::vector<std::string> resources;
};

struct Ranged { std::string kind; double value = 0; };

struct ShipDef {
    std::string id;                          // folder name/file name, e.g. "ENT" (ship+0x60 from 0x5108e0, 0x5150c6)
    std::string file;                        // name of the .SHP without extension (ship+0x6c, 0x515102), e.g. "KLDA" in folder KLID
    std::string name, klass;
    std::string object_type;                 // "Type:" of the objects/*.obj files (e.g. background for galaxies), lower case
    std::array<double, 3> max_acceleration{}, max_angular_acceleration{}, max_angular_velocity{};
    double max_velocity = 0, scale = 1, armor_rating = 1;
    std::vector<Generator> generators;
    std::vector<Resource> resources;
    std::vector<Connection> primary, secondary;
    std::vector<System> systems;
    std::vector<std::pair<std::string, std::string>> screens;      // Name -> .sdf
    std::string select_screen;
    std::vector<std::pair<std::string, std::string>> radar_sections;   // file -> resource/system
    std::string radar_base;
    std::map<std::string, double> damage_modifier;
    std::vector<std::string> immune_disable, immune_normal, immune_phaser, immune_photon, disable, disable_with_ship, blow_up, hide, red_alert, yellow_alert, green_alert;
    std::vector<std::pair<std::string, int>> recharge, activate_time;
    std::string death_condition, primary_name, secondary_name, photon_color, phaser_color, texture;
    double primary_damage = 0, secondary_damage = 0;
    int num_torpedoes = 100;   // ship+0x182/+0x184 (int16): constructor 0x5104e0 sets 100 (0x510713/0x510751), NumTorpedoes overrides it (0x51ab80)
    struct AnimationEntry { std::string trigger, lws, next; int dir = 1; };
    std::map<std::string, std::string> animations;                // name -> file (default:ent_def)
    std::vector<AnimationEntry> anim_list;                        // animation:trigger:[-]LWS[:next] (0x514aca)
    std::vector<Ranged> ranges;                                    // high/medium/low -> distance
    std::array<double, 3> personality{};
    std::vector<std::string> flee_when, attack_when;               // raw lines of the AI expression
    // cloaking limits in s (ship+0x428/+0x42c, preset to 10.0/30.0 at 0x51067e/0x510688, read with sscanf "%f" at 0x518330/0x518360)
    float min_recloak = 10.f, max_ai_cloaked = 30.f;               // MinTimeInSecToRecloak, MaxAITimeInSecCloaked
    std::map<std::string, std::string> other;                      // all other keys (secondary weapon, sounds, …)
    std::vector<std::string> unknown;                              // unrecognised lines
};

ShipDef parse_shipdef(const std::string& text, const std::string& id = "");

// Colour reader 0x519db0 (PhotonColor → +0x180; 0x51a040 for PhaserColor is built the same way): red/green/blue ignoring case (0x598a60) or "r,g,b", each atof · 31 truncated
// (0x5a7dd8, 0x596b58) → RGB555. Empty or without two commas: message, the default stays (fallback).
std::array<int, 3> shp_color5(const std::string& value, const std::array<int, 3>& fallback);

} // namespace sfa::data
