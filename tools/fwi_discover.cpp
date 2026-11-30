// fwi_discover - READ-ONLY hardware discovery and capability report.
//
// What it does:   reads /sys/bus/firewire/devices, /proc/asound, /proc/modules (plain text reads);
//                 with --probe-alsa <dev> it additionally queries ALSA hw_params limits.
// What it never does: open /dev/fw*, send AV/C or FCP frames, write any register, upload firmware,
//                 start an audio stream, or write to any file under /sys or /proc.
//
//   fwi_discover [--json] [--probe-alsa hw:NAME]
#include "../hardware/firewire/known_devices.hpp"
#include "../platform/export.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#ifdef FWI_HAVE_ALSA
#include <alsa/asoundlib.h>
#endif

using namespace fwi;

static std::string slurp(const std::string& path, std::size_t max = 4096) {
  std::ifstream f(path, std::ios::binary); if (!f) return {};
  std::string s(max, '\0'); f.read(&s[0], std::streamsize(max)); s.resize(std::size_t(f.gcount()));
  while (!s.empty() && (s.back() == '\n' || s.back() == '\0' || s.back() == ' ')) s.pop_back();
  return s;
}
static std::vector<std::string> list_dir(const std::string& p) {
  std::vector<std::string> v; if (DIR* d = opendir(p.c_str())) { while (dirent* e = readdir(d)) if (e->d_name[0] != '.') v.push_back(e->d_name); closedir(d); } std::sort(v.begin(), v.end()); return v;
}
static bool printable(const std::string& s) { return std::all_of(s.begin(), s.end(), [](unsigned char c) { return c == '\n' || c == '\t' || (c >= 32 && c < 127); }); }

struct Unit { std::string dir, modalias; bool parsed = false; std::uint32_t ven = 0, mo = 0, sp = 0, ver = 0; const fw::KnownDevice* known = nullptr; };
// modalias format used by the kernel for IEEE 1394 units: ieee1394:ven%08Xmo%08Xsp%08Xver%08X
// (CONFIRMED in drivers/firewire/core-device.c get_modalias(), upstream master, 2026-11-30; not yet observed on real hardware)
static bool parse_modalias(const std::string& m, Unit& u) {
  unsigned a, b, c, d; if (std::sscanf(m.c_str(), "ieee1394:ven%8Xmo%8Xsp%8Xver%8X", &a, &b, &c, &d) != 4) return false;
  u.ven = a; u.mo = b; u.sp = c; u.ver = d; return true;
}

int main(int argc, char** argv) {
  bool json = false; std::string probe;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--json") json = true;
    else if (a == "--probe-alsa" && i + 1 < argc) probe = argv[++i];
    else { std::fprintf(stderr, "usage: fwi_discover [--json] [--probe-alsa hw:NAME]\n"); return a == "--help" ? 0 : 2; }
  }
  std::ostringstream J; J << "{\n";
  auto say = [&](const std::string& s) { if (!json) std::cout << s << "\n"; };

  say("fwi_discover: read-only report (no device writes, no AV/C, no streaming)");
  // ---- kernel modules
  const std::string mods = slurp("/proc/modules", 1 << 20);
  std::vector<std::pair<std::string, bool>> modstate;
  for (const char* m : {"firewire_core", "firewire_ohci", "snd_firewire_lib", "snd_bebob"}) {
    const bool loaded = mods.find(std::string(m) + " ") == 0 || mods.find(std::string("\n") + m + " ") != std::string::npos || !slurp(std::string("/sys/module/") + m + "/initstate").empty();
    modstate.push_back({m, loaded}); say(std::string("module ") + m + ": " + (loaded ? "loaded" : "not loaded"));
  }
  J << "  \"modules\": {"; for (std::size_t i = 0; i < modstate.size(); ++i) J << (i ? ", " : "") << "\"" << modstate[i].first << "\": " << (modstate[i].second ? "true" : "false"); J << "},\n";

  // ---- IEEE 1394 bus
  const std::string bus = "/sys/bus/firewire/devices";
  std::vector<Unit> units; std::vector<std::string> nodes = list_dir(bus);
  if (nodes.empty()) say("IEEE 1394: no devices under " + bus + " (no FireWire controller, driver not loaded, or nothing connected)");
  for (const auto& n : nodes) {
    Unit u; u.dir = bus + "/" + n; u.modalias = slurp(u.dir + "/modalias", 256);
    std::string line = "1394 " + n;
    const std::string guid = slurp(u.dir + "/guid", 64); if (!guid.empty()) line += "  guid=" + guid;
    if (!u.modalias.empty() && parse_modalias(u.modalias, u)) {
      u.parsed = true; u.known = fw::find_known(u.ven, u.mo);
      char b[160]; std::snprintf(b, sizeof b, "  vendor=0x%08x model=0x%08x spec=0x%08x version=0x%08x", u.ven, u.mo, u.sp, u.ver); line += b;
      line += u.known ? std::string("  => KNOWN: ") + u.known->name : "  => not in project table";
    }
    say(line);
    if (u.known) say(std::string("      source note: ") + u.known->note);
    for (const auto& f : list_dir(u.dir)) {   // generic attribute dump: small printable text files only
      if (f == "modalias" || f == "guid" || f == "config_rom" || f == "uevent") continue;
      const std::string v = slurp(u.dir + "/" + f, 256); if (!v.empty() && printable(v) && v.find('\n') == std::string::npos) say("      " + f + " = " + v);
    }
    units.push_back(u);
  }
  J << "  \"firewire\": [";
  for (std::size_t i = 0; i < units.size(); ++i) {
    const auto& u = units[i]; char b[200]; std::snprintf(b, sizeof b, "%s{\"path\": \"%s\", \"parsed\": %s, \"vendor\": %u, \"model\": %u, \"known\": \"%s\"}", i ? ", " : "", json_escape(u.dir).c_str(), u.parsed ? "true" : "false", u.ven, u.mo, u.known ? json_escape(u.known->name).c_str() : "");
    J << b;
  }
  J << "],\n";

  // ---- ALSA cards
  const std::string cards = slurp("/proc/asound/cards", 1 << 16);
  say(cards.empty() ? "ALSA: no cards listed in /proc/asound/cards" : "ALSA cards:\n" + cards);
  J << "  \"alsa_cards\": \"" << json_escape(cards) << "\",\n";

  // ---- optional capability probe
  J << "  \"alsa_probe\": ";
  if (!probe.empty()) {
#ifdef FWI_HAVE_ALSA
    say("probing " + probe + " (hw_params limits only; no stream is started)");
    bool any = false; std::ostringstream pj; pj << "{\"device\": \"" << json_escape(probe) << "\"";
    for (snd_pcm_stream_t st : {SND_PCM_STREAM_PLAYBACK, SND_PCM_STREAM_CAPTURE}) {
      const char* dir = st == SND_PCM_STREAM_PLAYBACK ? "playback" : "capture"; snd_pcm_t* h = nullptr;
      if (snd_pcm_open(&h, probe.c_str(), st, SND_PCM_NONBLOCK) < 0) { say(std::string("  ") + dir + ": cannot open"); pj << ", \"" << dir << "\": null"; continue; }
      snd_pcm_hw_params_t* hw; snd_pcm_hw_params_alloca(&hw); snd_pcm_hw_params_any(h, hw);
      unsigned cmin = 0, cmax = 0, rmin = 0, rmax = 0; int d = 0; snd_pcm_uframes_t pmin = 0, pmax = 0;
      snd_pcm_hw_params_get_channels_min(hw, &cmin); snd_pcm_hw_params_get_channels_max(hw, &cmax); snd_pcm_hw_params_get_rate_min(hw, &rmin, &d); snd_pcm_hw_params_get_rate_max(hw, &rmax, &d);
      snd_pcm_hw_params_get_period_size_min(hw, &pmin, &d); snd_pcm_hw_params_get_period_size_max(hw, &pmax, &d);
      std::string fm, rates; for (snd_pcm_format_t f : {SND_PCM_FORMAT_S16_LE, SND_PCM_FORMAT_S24_3LE, SND_PCM_FORMAT_S24_LE, SND_PCM_FORMAT_S32_LE, SND_PCM_FORMAT_FLOAT_LE}) if (snd_pcm_hw_params_test_format(h, hw, f) == 0) fm += std::string(fm.empty() ? "" : ",") + snd_pcm_format_name(f);
      for (unsigned r : {32000u, 44100u, 48000u, 88200u, 96000u, 176400u, 192000u}) if (snd_pcm_hw_params_test_rate(h, hw, r, 0) == 0) rates += std::string(rates.empty() ? "" : ",") + std::to_string(r);
      char b[300]; std::snprintf(b, sizeof b, "  %s: channels %u..%u, rate %u..%u Hz, period %lu..%lu frames", dir, cmin, cmax, rmin, rmax, (unsigned long)pmin, (unsigned long)pmax); say(b);
      say("    formats: " + fm); say("    discrete rates accepted: " + rates);
      pj << ", \"" << dir << "\": {\"channels_min\": " << cmin << ", \"channels_max\": " << cmax << ", \"formats\": \"" << fm << "\", \"rates\": \"" << rates << "\"}";
      snd_pcm_close(h); any = true;
    }
    pj << "}"; J << pj.str() << ",\n"; if (!any) say("  (device could not be opened)");
#else
    say("this build has no ALSA support; --probe-alsa unavailable"); J << "null,\n";
#endif
  } else J << "null,\n";
  J << "  \"read_only\": true\n}\n";
  if (json) std::cout << J.str();
  else if (units.empty()) say("\nResult: no FireWire units found. Nothing was written to any device.");
  return 0;
}
