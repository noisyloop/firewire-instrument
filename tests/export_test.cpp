#include "check.hpp"
#include "../platform/export.hpp"
#include <fstream>
#include <sstream>
using namespace fwi;

static std::string slurp(const std::string& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static std::uint32_t rd32(const std::string& s, std::size_t o) { return std::uint32_t((unsigned char)s[o]) | (std::uint32_t((unsigned char)s[o + 1]) << 8) | (std::uint32_t((unsigned char)s[o + 2]) << 16) | (std::uint32_t((unsigned char)s[o + 3]) << 24); }

TEST(metadata_json_labels_origin_and_escapes) {
  ExperimentMetadata m; m.experiment = "t\"est\n"; m.notes = "tab\there \\ back"; m.extra["k\"ey"] = "v"; m.sample_rate = 48000; m.latency_samples = NAN;
  const auto j = metadata_json(m);
  CHECK(j.find("\"data_origin\": \"simulated\"") != std::string::npos);        // default origin is the SAFE one
  CHECK(j.find("t\\\"est\\n") != std::string::npos); CHECK(j.find("tab\\there \\\\ back") != std::string::npos); CHECK(j.find("k\\\"ey") != std::string::npos);
  CHECK(j.find("\"latency_samples\": null") != std::string::npos);              // non-finite -> null, never invalid JSON
  CHECK(j.find("\"device_model\": \"unknown\"") != std::string::npos);          // never guessed
  CHECK(j.find("\"software_version\"") != std::string::npos);
  CHECK(json_escape(std::string("\x01", 1)) == "\\u0001");
}
TEST(csv_writer_header_and_rows) {
  const std::string p = "export_test.csv"; ExperimentMetadata m; m.data_origin = "simulated"; m.extra["quality_codes"] = "0=ok";
  CsvWriter w; CHECK(w.open(p, m, {"a", "b"})); w.row({1.5, NAN}); w.row({2, 3}); CHECK(w.close());
  const auto t = slurp(p);
  CHECK(t.find("SIMULATED - NOT A PHYSICAL MEASUREMENT") != std::string::npos); CHECK(t.find("# quality_codes: 0=ok") != std::string::npos);
  CHECK(t.find("\na,b\n1.5,nan\n2,3\n") != std::string::npos);
  ExperimentMetadata r; r.data_origin = "measured"; CsvWriter w2; CHECK(w2.open(p, r, {"x"})); w2.close(); CHECK(slurp(p).find("SIMULATED") == std::string::npos);
  CsvWriter bad; CHECK(!bad.open("/nonexistent_dir_zz/x.csv", m, {"a"}));
  std::remove(p.c_str());
}
TEST(wav_writer_produces_valid_float_wav) {
  const std::string p = "export_test.wav"; WavWriter w; CHECK(w.open(p, 3, 48000));
  std::vector<float> buf(3 * 100); for (std::size_t i = 0; i < buf.size(); ++i) buf[i] = float(i) * 0.001f;
  w.write(buf.data(), 100); w.write(buf.data(), 50); CHECK(w.frames() == 150); CHECK(w.close());
  const auto t = slurp(p);
  CHECK(t.substr(0, 4) == "RIFF" && t.substr(8, 4) == "WAVE" && t.substr(12, 4) == "fmt " && t.substr(36, 4) == "data");
  CHECK(rd32(t, 4) == 36 + 150 * 3 * 4); CHECK(rd32(t, 40) == 150 * 3 * 4); CHECK(t.size() == 44 + 150 * 3 * 4);
  CHECK((unsigned char)t[20] == 3 && (unsigned char)t[22] == 3);   // format 3 = IEEE float, 3 channels
  CHECK(rd32(t, 24) == 48000); CHECK(rd32(t, 28) == 48000 * 12); CHECK((unsigned char)t[32] == 12 && (unsigned char)t[34] == 32);
  float v; std::uint32_t u = rd32(t, 44 + 4 * 5); std::memcpy(&v, &u, 4); CHECK_NEAR(v, 0.005, 1e-7);   // round trip of sample 5
  WavWriter bad; CHECK(!bad.open(p, 0, 48000)); CHECK(!bad.open(p, 2, 10));
  std::remove(p.c_str());
}
TEST_MAIN()
