// Tests of lib/web/json_stream (Z-743): the chunk writer (bounded buffer, sends, sink failure, discard), the key
// escape against ArduinoJson's serializer, the composer (members, containers, misuse) and, on real replies of the
// KC868-A8 (fixtures.h), that a reply streamed in the sections of its handler is byte-identical to serializeJson() of
// the whole document, at every chunk size; the element finder of stored JSON text (devices list, tricky and
// malformed text).

#include <unity.h>

#include <ArduinoJson.h>

#include <cstring>
#include <string>
#include <vector>

#include "fixtures.h"
#include "json_stream.h"

using json_stream::ChunkWriter;
using json_stream::Composer;

namespace
{

// Collects what the sink got: the bytes, the number of calls, the smallest call, and a call count after which the
// sink refuses (0 = never).
struct Collect
{
  std::string out;
  std::size_t calls = 0;
  std::size_t smallest = static_cast<std::size_t>(-1);
  std::size_t fail_after = 0;
};

// Sink of the tests: appends the bytes; refuses the call number `fail_after` + 1 when set.
bool collect(void *ctx, const char *data, std::size_t len)
{
  auto *c = static_cast<Collect *>(ctx);
  if (c->fail_after != 0 && c->calls >= c->fail_after)
  {
    ++c->calls;
    return false;
  }
  ++c->calls;
  c->smallest = len < c->smallest ? len : c->smallest;
  c->out.append(data, len);
  return true;
}

// serializeJson() of `doc` as a string: the bytes of the reply built whole.
std::string whole(const JsonDocument &doc)
{
  std::string s;
  serializeJson(doc, s);
  return s;
}

// True when `path` (dot-separated keys from the root) is one of the containers the handler streams element by
// element (or member by member).
bool split_here(const std::string &path, const std::vector<std::string> &splits)
{
  for (const std::string &s : splits)
  {
    if (s == path)
    {
      return true;
    }
  }
  return false;
}

void stream_object(Composer &c, JsonObjectConst o, const std::string &path, const std::vector<std::string> &splits,
                   bool grouped);

// Streams array `a` at `path`: every element through its own small document, a split element container recursively.
void stream_array(Composer &c, JsonArrayConst a, const std::string &path, const std::vector<std::string> &splits,
                  bool grouped)
{
  for (JsonVariantConst v : a)
  {
    const std::string child = path + "[]";
    if (v.is<JsonObjectConst>() && split_here(child, splits))
    {
      TEST_ASSERT_TRUE(c.open_object(nullptr));
      stream_object(c, v.as<JsonObjectConst>(), child, splits, grouped);
      TEST_ASSERT_TRUE(c.close());
      continue;
    }
    JsonDocument piece;
    piece.set(v);
    TEST_ASSERT_TRUE(c.element(piece.as<JsonVariantConst>()));
  }
}

// Streams the members of `o` at `path` like a handler: a split member as an opened container, every other member in
// a section document (one per member, or all consecutive ones together when `grouped`).
void stream_object(Composer &c, JsonObjectConst o, const std::string &path, const std::vector<std::string> &splits,
                   bool grouped)
{
  JsonDocument section;
  section.to<JsonObject>();
  for (JsonPairConst kv : o)
  {
    const std::string child = path.empty() ? std::string(kv.key().c_str()) : path + "." + kv.key().c_str();
    const bool split = split_here(child, splits) && (kv.value().is<JsonArrayConst>() ||
                                                    kv.value().is<JsonObjectConst>());
    if (!split)
    {
      section[kv.key()] = kv.value();
      if (!grouped)
      {
        TEST_ASSERT_TRUE(c.members(section.as<JsonObjectConst>()));
        section.clear();
        section.to<JsonObject>();
      }
      continue;
    }
    TEST_ASSERT_TRUE(c.members(section.as<JsonObjectConst>()));
    section.clear();
    section.to<JsonObject>();
    if (kv.value().is<JsonArrayConst>())
    {
      TEST_ASSERT_TRUE(c.open_array(kv.key().c_str()));
      stream_array(c, kv.value().as<JsonArrayConst>(), child, splits, grouped);
    }
    else
    {
      TEST_ASSERT_TRUE(c.open_object(kv.key().c_str()));
      stream_object(c, kv.value().as<JsonObjectConst>(), child, splits, grouped);
    }
    TEST_ASSERT_TRUE(c.close());
  }
  TEST_ASSERT_TRUE(c.members(section.as<JsonObjectConst>()));
}

// Streams fixture `json` with the handler's split containers at chunk size `cap`; returns the sink's bytes.
std::string stream_fixture(const JsonDocument &doc, const std::vector<std::string> &splits, std::size_t cap,
                           bool grouped)
{
  std::vector<char> buf(cap);
  Collect col;
  ChunkWriter w(buf.data(), cap, collect, &col);
  Composer c(w);
  TEST_ASSERT_TRUE(c.begin_object());
  stream_object(c, doc.as<JsonObjectConst>(), "", splits, grouped);
  TEST_ASSERT_TRUE(c.finish());
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_TRUE(col.smallest > 0);
  return col.out;
}

// Parses fixture `json` and checks the streamed reply against the whole one at several chunk sizes, with one member
// per section and with grouped sections.
void check_fixture(const char *json, const std::vector<std::string> &splits)
{
  JsonDocument doc;
  TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, json).code());
  const std::string expected = whole(doc);
  TEST_ASSERT_TRUE(expected.size() > 1000);
  for (const std::size_t cap : {std::size_t{1}, std::size_t{7}, std::size_t{256}, std::size_t{1024},
                                std::size_t{4096}, expected.size() + 1})
  {
    TEST_ASSERT_EQUAL_STRING(expected.c_str(), stream_fixture(doc, splits, cap, false).c_str());
    TEST_ASSERT_EQUAL_STRING(expected.c_str(), stream_fixture(doc, splits, cap, true).c_str());
  }
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Every byte 1..255 as a key is escaped exactly as ArduinoJson serialises the same key.
void test_write_string_matches_arduinojson()
{
  for (int b = 1; b < 256; ++b)
  {
    char key[4] = {'a', static_cast<char>(b), 'z', '\0'};
    JsonDocument doc;
    doc[static_cast<const char *>(key)] = 1;
    const std::string expected = whole(doc);
    char buf[16];
    Collect col;
    ChunkWriter w(buf, sizeof buf, collect, &col);
    Composer c(w);
    TEST_ASSERT_TRUE(c.begin_object());
    TEST_ASSERT_TRUE(c.open_array(key));
    JsonDocument one;
    one.set(1);
    TEST_ASSERT_TRUE(c.element(one.as<JsonVariantConst>()));
    TEST_ASSERT_TRUE(c.finish());
    TEST_ASSERT_TRUE(w.flush());
    std::string want = expected;
    want.replace(want.find(":1"), 2, ":[1]");
    TEST_ASSERT_EQUAL_STRING(want.c_str(), col.out.c_str());
  }
}

// Members of two section documents join into one object with one comma; an empty section adds nothing.
void test_members_join_sections()
{
  char buf[64];
  Collect col;
  ChunkWriter w(buf, sizeof buf, collect, &col);
  Composer c(w);
  JsonDocument a;
  a["x"] = 1;
  a["s"] = "t\"u";
  JsonDocument empty;
  empty.to<JsonObject>();
  JsonDocument b;
  b["y"]["z"] = true;
  TEST_ASSERT_TRUE(c.begin_object());
  TEST_ASSERT_TRUE(c.members(empty.as<JsonObjectConst>()));
  TEST_ASSERT_TRUE(c.members(a.as<JsonObjectConst>()));
  TEST_ASSERT_TRUE(c.members(empty.as<JsonObjectConst>()));
  TEST_ASSERT_TRUE(c.members(b.as<JsonObjectConst>()));
  TEST_ASSERT_TRUE(c.finish());
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_EQUAL_STRING("{\"x\":1,\"s\":\"t\\\"u\",\"y\":{\"z\":true}}", col.out.c_str());
}

// Containers opened inside objects and arrays, empty ones included, close in order; finish closes the rest.
void test_nested_containers_and_finish()
{
  char buf[8];
  Collect col;
  ChunkWriter w(buf, sizeof buf, collect, &col);
  Composer c(w);
  JsonDocument n;
  n.set(2);
  TEST_ASSERT_TRUE(c.begin_object());
  TEST_ASSERT_TRUE(c.open_array("a"));
  TEST_ASSERT_TRUE(c.open_object(nullptr));
  TEST_ASSERT_TRUE(c.close());
  TEST_ASSERT_TRUE(c.open_array(nullptr));
  TEST_ASSERT_TRUE(c.element(n.as<JsonVariantConst>()));
  TEST_ASSERT_TRUE(c.element(n.as<JsonVariantConst>()));
  TEST_ASSERT_TRUE(c.close());
  TEST_ASSERT_TRUE(c.close());
  TEST_ASSERT_TRUE(c.open_object("o"));
  TEST_ASSERT_TRUE(c.open_array("e"));
  TEST_ASSERT_EQUAL(3u, c.depth());
  TEST_ASSERT_TRUE(c.finish());
  TEST_ASSERT_EQUAL(0u, c.depth());
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_EQUAL_STRING("{\"a\":[{},[2,2]],\"o\":{\"e\":[]}}", col.out.c_str());
}

// A root array takes elements; a second root is refused.
void test_root_array_and_second_root()
{
  char buf[32];
  Collect col;
  ChunkWriter w(buf, sizeof buf, collect, &col);
  Composer c(w);
  JsonDocument s;
  s.set("x");
  TEST_ASSERT_TRUE(c.begin_array());
  TEST_ASSERT_TRUE(c.element(s.as<JsonVariantConst>()));
  TEST_ASSERT_TRUE(c.finish());
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_EQUAL_STRING("[\"x\"]", col.out.c_str());
  TEST_ASSERT_FALSE(c.begin_object());
  TEST_ASSERT_TRUE(c.failed());
}

// Calls that do not fit the open container fail the composer for good; nothing is written after the failure.
void test_misuse_fails()
{
  JsonDocument v;
  v.set(1);
  JsonDocument obj;
  obj["k"] = 1;
  {
    char buf[32];
    Collect col;
    ChunkWriter w(buf, sizeof buf, collect, &col);
    Composer c(w);
    TEST_ASSERT_FALSE(c.close());
    TEST_ASSERT_FALSE(c.begin_object());
    TEST_ASSERT_FALSE(c.finish());
    TEST_ASSERT_EQUAL(0u, w.total());
  }
  {
    char buf[32];
    Collect col;
    ChunkWriter w(buf, sizeof buf, collect, &col);
    Composer c(w);
    TEST_ASSERT_TRUE(c.begin_object());
    TEST_ASSERT_FALSE(c.element(v.as<JsonVariantConst>()));
    TEST_ASSERT_FALSE(c.open_object("k"));
    TEST_ASSERT_EQUAL(1u, w.total());
  }
  {
    char buf[32];
    Collect col;
    ChunkWriter w(buf, sizeof buf, collect, &col);
    Composer c(w);
    TEST_ASSERT_TRUE(c.begin_array());
    TEST_ASSERT_FALSE(c.members(obj.as<JsonObjectConst>()));
  }
  {
    char buf[32];
    Collect col;
    ChunkWriter w(buf, sizeof buf, collect, &col);
    Composer c(w);
    TEST_ASSERT_TRUE(c.begin_array());
    TEST_ASSERT_FALSE(c.open_array("k"));
  }
  {
    char buf[32];
    Collect col;
    ChunkWriter w(buf, sizeof buf, collect, &col);
    Composer c(w);
    TEST_ASSERT_TRUE(c.begin_object());
    TEST_ASSERT_FALSE(c.open_object(nullptr));
  }
  {
    char buf[32];
    Collect col;
    ChunkWriter w(buf, sizeof buf, collect, &col);
    Composer c(w);
    TEST_ASSERT_TRUE(c.begin_object());
    TEST_ASSERT_FALSE(c.members(JsonObjectConst()));
  }
}

// kMaxDepth levels open; one more fails.
void test_depth_limit()
{
  char buf[64];
  Collect col;
  ChunkWriter w(buf, sizeof buf, collect, &col);
  Composer c(w);
  TEST_ASSERT_TRUE(c.begin_array());
  for (std::size_t i = 1; i < Composer::kMaxDepth; ++i)
  {
    TEST_ASSERT_TRUE(c.open_array(nullptr));
  }
  TEST_ASSERT_EQUAL(Composer::kMaxDepth, c.depth());
  TEST_ASSERT_FALSE(c.open_array(nullptr));
  TEST_ASSERT_TRUE(c.failed());
}

// The buffer holds at most `cap` bytes: a full buffer is sent before the next byte; flush of an empty buffer sends
// nothing; the total counts every byte.
void test_chunk_boundaries()
{
  char buf[4];
  Collect col;
  ChunkWriter w(buf, sizeof buf, collect, &col);
  const std::uint8_t data[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i'};
  TEST_ASSERT_EQUAL(4u, w.write(data, 4));
  TEST_ASSERT_EQUAL(0u, w.sends());
  TEST_ASSERT_EQUAL(4u, w.pending());
  TEST_ASSERT_EQUAL(1u, w.write(data[4]));
  TEST_ASSERT_EQUAL(1u, w.sends());
  TEST_ASSERT_EQUAL(1u, w.pending());
  TEST_ASSERT_EQUAL(4u, w.write(data + 5, 4));
  TEST_ASSERT_EQUAL(2u, w.sends());
  TEST_ASSERT_EQUAL(1u, w.pending());
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_EQUAL(3u, w.sends());
  TEST_ASSERT_EQUAL(9u, w.total());
  TEST_ASSERT_EQUAL_STRING("abcdefghi", col.out.c_str());
  TEST_ASSERT_EQUAL(1u, col.smallest);
}

// A buffer of capacity 0 behaves as capacity 1.
void test_zero_capacity()
{
  char buf[1];
  Collect col;
  ChunkWriter w(buf, 0, collect, &col);
  const std::uint8_t data[] = {'x', 'y'};
  TEST_ASSERT_EQUAL(2u, w.write(data, 2));
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_EQUAL(2u, col.calls);
  TEST_ASSERT_EQUAL_STRING("xy", col.out.c_str());
}

// After the sink refuses once, nothing more reaches it and every write and flush reports the failure; the composer
// reports it too.
void test_sink_failure_stops()
{
  char buf[2];
  Collect col;
  col.fail_after = 1;
  ChunkWriter w(buf, sizeof buf, collect, &col);
  Composer c(w);
  JsonDocument doc;
  doc["long"] = "0123456789";
  TEST_ASSERT_TRUE(c.begin_object());
  TEST_ASSERT_FALSE(c.members(doc.as<JsonObjectConst>()));
  TEST_ASSERT_TRUE(w.failed());
  TEST_ASSERT_TRUE(c.failed());
  TEST_ASSERT_EQUAL(2u, col.calls);
  TEST_ASSERT_EQUAL(0u, w.write(static_cast<std::uint8_t>('x')));
  TEST_ASSERT_FALSE(w.flush());
  TEST_ASSERT_EQUAL(2u, col.calls);
  TEST_ASSERT_EQUAL_STRING("{\"", col.out.c_str());
}

// A writer without a sink fails on the first send.
void test_no_sink_fails()
{
  char buf[2];
  ChunkWriter w(buf, sizeof buf, nullptr, nullptr);
  const std::uint8_t data[] = {'a', 'b', 'c'};
  TEST_ASSERT_EQUAL(0u, w.write(data, 3));
  TEST_ASSERT_TRUE(w.failed());
}

// discard() drops the buffered bytes without sending them; the writer goes on.
void test_discard()
{
  char buf[8];
  Collect col;
  ChunkWriter w(buf, sizeof buf, collect, &col);
  w.write(static_cast<std::uint8_t>('a'));
  TEST_ASSERT_EQUAL('a', w.data()[0]);
  w.discard();
  TEST_ASSERT_EQUAL(0u, w.pending());
  w.write(static_cast<std::uint8_t>('b'));
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_EQUAL_STRING("b", col.out.c_str());
  TEST_ASSERT_EQUAL(2u, w.total());
}

// GET /api/status in its handler's sections (every top-level member a section) equals the whole reply.
void test_fixture_status()
{
  check_fixture(fixtures::kStatus, {});
}

// GET /api/memory with the registry blocks, the task stacks and the boot steps streamed element by element.
void test_fixture_memory()
{
  check_fixture(fixtures::kMemory, {"sram", "sram.blocks", "psram", "stacks", "boot_steps"});
}

// GET /api/clu/devices with the catalogue types and the modules streamed element by element.
void test_fixture_devices()
{
  check_fixture(fixtures::kDevices, {"types", "modules"});
}

// GET /api/plugins/state with the channels, the 1-Wire sensors and the expanders streamed element by element.
void test_fixture_plugins_state()
{
  check_fixture(fixtures::kPluginsState, {"channels", "onewire", "onewire.sensors", "expanders"});
}

// GET /api/board/pins with the pins and the board functions streamed element by element.
void test_fixture_board_pins()
{
  check_fixture(fixtures::kBoardPins, {"pins", "functions"});
}

// GET /api/plugins/onewire/sensors with the candidates streamed element by element.
void test_fixture_onewire_sensors()
{
  check_fixture(fixtures::kOnewireSensors, {"candidates"});
}

// The modules of the devices fixture stored as text (compact and pretty): every element span parses to the same
// module, the index after the last is End.
void test_array_element_devices()
{
  JsonDocument fixture;
  TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(fixture, fixtures::kDevices).code());
  JsonDocument stored;
  stored["schema"] = 1;
  stored["rev"] = fixture["rev"];
  stored["modules"] = fixture["modules"];
  std::string compact;
  serializeJson(stored, compact);
  std::string pretty;
  serializeJsonPretty(stored, pretty);
  const std::size_t count = fixture["modules"].size();
  TEST_ASSERT_TRUE(count > 5);
  for (const std::string *text : {&compact, &pretty})
  {
    for (std::size_t i = 0; i < count; ++i)
    {
      std::size_t b = 0;
      std::size_t e = 0;
      TEST_ASSERT_TRUE(json_stream::array_element(text->data(), text->size(), "modules", i, b, e) ==
                       json_stream::ElementFind::Found);
      JsonDocument one;
      TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(one, text->data() + b, e - b).code());
      std::string want;
      serializeJson(fixture["modules"][i], want);
      TEST_ASSERT_EQUAL_STRING(want.c_str(), whole(one).c_str());
    }
    std::size_t b = 0;
    std::size_t e = 0;
    TEST_ASSERT_TRUE(json_stream::array_element(text->data(), text->size(), "modules", count, b, e) ==
                     json_stream::ElementFind::End);
  }
}

// Brackets, quotes and the key inside strings and nested values do not mislead the scanner; literals and numbers
// are elements too.
void test_array_element_tricky_text()
{
  const char *t = R"({"a" : {"modules":[9]}, "s":"x\"]}modules", "modules" :[ "]\"" , {"k":[1,{"z":"]"}]},)"
                  R"( 12 ,true,null ] , "z":0})";
  const std::size_t n = std::strlen(t);
  const char *want[] = {R"("]\"")", R"({"k":[1,{"z":"]"}]})", "12", "true", "null"};
  for (std::size_t i = 0; i < 5; ++i)
  {
    std::size_t b = 0;
    std::size_t e = 0;
    TEST_ASSERT_TRUE(json_stream::array_element(t, n, "modules", i, b, e) == json_stream::ElementFind::Found);
    TEST_ASSERT_EQUAL_STRING(want[i], std::string(t + b, e - b).c_str());
  }
  std::size_t b = 0;
  std::size_t e = 0;
  TEST_ASSERT_TRUE(json_stream::array_element(t, n, "modules", 5, b, e) == json_stream::ElementFind::End);
  TEST_ASSERT_TRUE(json_stream::array_element(t, n, "a", 0, b, e) == json_stream::ElementFind::NoArray);
}

// Empty array: End; a missing key, a member that is not an array, a root that is not an object, malformed text
// (unclosed string or container, trailing comma, missing colon or separator) and null pointers: NoArray.
void test_array_element_bad_text()
{
  struct Case
  {
    const char *text;
    json_stream::ElementFind want;
  };
  const Case cases[] = {
      {R"({"modules":[]})", json_stream::ElementFind::End},
      {R"({"modules": [ ] })", json_stream::ElementFind::End},
      {R"({"other":[1]})", json_stream::ElementFind::NoArray},
      {R"({"modules":{"0":1}})", json_stream::ElementFind::NoArray},
      {R"([{"modules":[1]}])", json_stream::ElementFind::NoArray},
      {R"({"modules":["abc)", json_stream::ElementFind::NoArray},
      {R"({"modules":[{"a":1)", json_stream::ElementFind::NoArray},
      {R"({"modules":[1,])", json_stream::ElementFind::NoArray},
      {R"({"modules" [1]})", json_stream::ElementFind::NoArray},
      {R"({"x":1 "modules":[1]})", json_stream::ElementFind::NoArray},
      {R"({"x":"un)", json_stream::ElementFind::NoArray},
      {R"({"x":)", json_stream::ElementFind::NoArray},
      {R"({"modules":[1 2]})", json_stream::ElementFind::NoArray},
      {"", json_stream::ElementFind::NoArray},
  };
  for (const Case &c : cases)
  {
    std::size_t b = 7;
    std::size_t e = 7;
    const json_stream::ElementFind got = json_stream::array_element(c.text, std::strlen(c.text), "modules", 1, b, e);
    TEST_ASSERT_TRUE_MESSAGE(got == c.want, c.text);
    TEST_ASSERT_EQUAL(0u, b);
  }
  std::size_t b = 0;
  std::size_t e = 0;
  TEST_ASSERT_TRUE(json_stream::array_element(nullptr, 0, "modules", 0, b, e) == json_stream::ElementFind::NoArray);
  TEST_ASSERT_TRUE(json_stream::array_element("{}", 2, nullptr, 0, b, e) == json_stream::ElementFind::NoArray);
}

// member_span: the value of a root member (number, string with escapes, container, last member), Missing for an
// absent key or an empty object, Malformed for a text that is not an object or breaks before the member.
void test_member_span()
{
  const char *t = R"( { "schema" : 1, "name":"a\"}b", "rev":42 , "modules":[{"rev":7}] } )";
  const std::size_t n = std::strlen(t);
  std::size_t b = 0;
  std::size_t e = 0;
  TEST_ASSERT_TRUE(json_stream::member_span(t, n, "rev", b, e) == json_stream::MemberFind::Found);
  TEST_ASSERT_EQUAL_STRING("42", std::string(t + b, e - b).c_str());
  TEST_ASSERT_TRUE(json_stream::member_span(t, n, "name", b, e) == json_stream::MemberFind::Found);
  TEST_ASSERT_EQUAL_STRING(R"("a\"}b")", std::string(t + b, e - b).c_str());
  TEST_ASSERT_TRUE(json_stream::member_span(t, n, "modules", b, e) == json_stream::MemberFind::Found);
  TEST_ASSERT_EQUAL_STRING(R"([{"rev":7}])", std::string(t + b, e - b).c_str());
  TEST_ASSERT_TRUE(json_stream::member_span(t, n, "nope", b, e) == json_stream::MemberFind::Missing);
  TEST_ASSERT_EQUAL(0u, b);
  TEST_ASSERT_TRUE(json_stream::member_span("{}", 2, "rev", b, e) == json_stream::MemberFind::Missing);
  TEST_ASSERT_TRUE(json_stream::member_span("[1]", 3, "rev", b, e) == json_stream::MemberFind::Malformed);
  TEST_ASSERT_TRUE(json_stream::member_span(R"({"a":1 "rev":2})", 15, "rev", b, e) ==
                   json_stream::MemberFind::Malformed);
  TEST_ASSERT_TRUE(json_stream::member_span(R"({"rev":)", 7, "rev", b, e) == json_stream::MemberFind::Malformed);
  TEST_ASSERT_TRUE(json_stream::member_span(nullptr, 0, "rev", b, e) == json_stream::MemberFind::Malformed);
  TEST_ASSERT_TRUE(json_stream::member_span("{}", 2, nullptr, b, e) == json_stream::MemberFind::Malformed);
}

// member writes a whole document under one key exactly as the same value inside one document, after the members
// before it; it is refused outside an object and without a key.
void test_member()
{
  JsonDocument file;
  file["board"] = "kc868-a8";
  file["modes"].add(1);
  file["modes"].add(2);
  JsonDocument doc;
  doc["a"] = 1;
  doc["plugins"]["board"] = file;
  doc["plugins"]["n"] = 5;
  JsonDocument five;
  five.set(5);
  char buf[16];
  Collect col;
  ChunkWriter w(buf, sizeof buf, collect, &col);
  Composer c(w);
  JsonDocument a;
  a["a"] = 1;
  TEST_ASSERT_TRUE(c.begin_object());
  TEST_ASSERT_TRUE(c.members(a.as<JsonObjectConst>()));
  TEST_ASSERT_TRUE(c.open_object("plugins"));
  TEST_ASSERT_TRUE(c.member("board", file.as<JsonVariantConst>()));
  TEST_ASSERT_TRUE(c.member("n", five.as<JsonVariantConst>()));
  TEST_ASSERT_TRUE(c.finish());
  TEST_ASSERT_TRUE(w.flush());
  TEST_ASSERT_EQUAL_STRING(whole(doc).c_str(), col.out.c_str());
  {
    Collect col2;
    ChunkWriter w2(buf, sizeof buf, collect, &col2);
    Composer c2(w2);
    TEST_ASSERT_TRUE(c2.begin_array());
    TEST_ASSERT_FALSE(c2.member("k", five.as<JsonVariantConst>()));
  }
  {
    Collect col3;
    ChunkWriter w3(buf, sizeof buf, collect, &col3);
    Composer c3(w3);
    TEST_ASSERT_TRUE(c3.begin_object());
    TEST_ASSERT_FALSE(c3.member(nullptr, five.as<JsonVariantConst>()));
  }
}

// Z-772 RootScan helpers: the watched keys of the devices PUT and a scan fed whole or one byte at a time.
const char *const kScanKeys[] = {"schema", "rev", "modules"};

// Feeds `text` to `scan` in pieces of `piece` bytes (0 = whole).
void scan_in_pieces(json_stream::RootScan &scan, const char *text, std::size_t piece)
{
  const std::size_t len = std::strlen(text);
  const std::size_t step = piece == 0 ? len : piece;
  for (std::size_t at = 0; at < len; at += step)
  {
    scan.feed(text + at, len - at < step ? len - at : step);
  }
}

// The page's body: schema and rev as scalars, modules as an array; the same result whole and byte by byte.
void test_root_scan_page_body()
{
  const char *text = "{\"schema\":1,\"rev\":12,\"modules\":[{\"type\":\"A\",\"name\":\"x}]\\\"\"}]}";
  for (std::size_t piece : {static_cast<std::size_t>(0), static_cast<std::size_t>(1), static_cast<std::size_t>(5)})
  {
    json_stream::RootScan scan(kScanKeys, 3);
    scan_in_pieces(scan, text, piece);
    TEST_ASSERT_TRUE(scan.done());
    TEST_ASSERT_FALSE(scan.failed());
    TEST_ASSERT_EQUAL_STRING("1", scan.scalar(0));
    TEST_ASSERT_EQUAL_STRING("12", scan.scalar(1));
    TEST_ASSERT_TRUE(scan.seen(2));
    TEST_ASSERT_EQUAL_CHAR('[', scan.first(2));
    TEST_ASSERT_NULL(scan.scalar(2));
  }
}

// A GET reply sent back: nested members before rev (strings with braces, quotes and escapes, arrays of objects) do
// not confuse the root keys; a nested "rev" is not the root one; white space anywhere.
void test_root_scan_skips_nested()
{
  const char *text = "{ \"schema\" : 1 , \"types\" : [ {\"rev\": 99, \"n\": \"a\\\\\"}, \"{[\"] ,\n"
                     "\"x\\\"rev\": 5, \"rev\"\t:\t7 ,\"modules\": null }";
  json_stream::RootScan scan(kScanKeys, 3);
  scan_in_pieces(scan, text, 1);
  TEST_ASSERT_TRUE(scan.done());
  TEST_ASSERT_EQUAL_STRING("7", scan.scalar(1));
  TEST_ASSERT_EQUAL_STRING("null", scan.scalar(2));
  TEST_ASSERT_EQUAL_CHAR('n', scan.first(2));
}

// Before the value is complete nothing is seen; a scalar ends only at its terminator (also across pieces).
void test_root_scan_partial()
{
  json_stream::RootScan scan(kScanKeys, 3);
  scan.feed("{\"rev\":1", 8);
  TEST_ASSERT_FALSE(scan.seen(1));
  TEST_ASSERT_NULL(scan.scalar(1));
  TEST_ASSERT_EQUAL_CHAR('\0', scan.first(0));
  scan.feed("23,", 3);
  TEST_ASSERT_EQUAL_STRING("123", scan.scalar(1));
  TEST_ASSERT_FALSE(scan.seen(0));
  TEST_ASSERT_FALSE(scan.done());
}

// Strings, containers and long tokens have no scalar text; a repeated key keeps its last value; an escaped or long
// key never matches.
void test_root_scan_kinds()
{
  json_stream::RootScan scan(kScanKeys, 3);
  scan_in_pieces(scan,
                 "{\"schema\":\"1\",\"rev\":{\"a\":1},\"modules\":123456789012345678901234567890,"
                 "\"re\\u0076\":3,\"schemaschemaschema\":2}",
                 0);
  TEST_ASSERT_TRUE(scan.done());
  TEST_ASSERT_TRUE(scan.seen(0));
  TEST_ASSERT_EQUAL_CHAR('"', scan.first(0));
  TEST_ASSERT_NULL(scan.scalar(0));
  TEST_ASSERT_EQUAL_CHAR('{', scan.first(1));
  TEST_ASSERT_NULL(scan.scalar(1));
  TEST_ASSERT_TRUE(scan.seen(2));
  TEST_ASSERT_NULL(scan.scalar(2));
  json_stream::RootScan twice(kScanKeys, 3);
  scan_in_pieces(twice, "{\"rev\":1,\"rev\":\"x\",\"schema\":1,\"schema\":2 }", 0);
  TEST_ASSERT_NULL(twice.scalar(1));
  TEST_ASSERT_EQUAL_CHAR('"', twice.first(1));
  TEST_ASSERT_EQUAL_STRING("2", twice.scalar(0));
}

// Text that is not an object fails; bytes after the root are ignored; out-of-range indexes and more keys than
// kMaxWatch are safe.
void test_root_scan_bad_text()
{
  for (const char *bad : {"[1]", "{1:2}", "{\"rev\" 1}", "{\"rev\":1 2}", "x"})
  {
    json_stream::RootScan scan(kScanKeys, 3);
    scan_in_pieces(scan, bad, 0);
    TEST_ASSERT_TRUE_MESSAGE(scan.failed(), bad);
  }
  json_stream::RootScan scan(kScanKeys, 3);
  scan_in_pieces(scan, "{}garbage", 0);
  TEST_ASSERT_TRUE(scan.done());
  TEST_ASSERT_FALSE(scan.seen(7));
  TEST_ASSERT_EQUAL_CHAR('\0', scan.first(7));
  TEST_ASSERT_NULL(scan.scalar(7));
  const char *const many[] = {"a", "b", "c", "d", "e"};
  json_stream::RootScan wide(many, 5);
  scan_in_pieces(wide, "{\"e\":1,\"d\":2}", 0);
  TEST_ASSERT_NULL(wide.scalar(4));
  TEST_ASSERT_EQUAL_STRING("2", wide.scalar(3));
}

// Unity runner of the JSON stream tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_write_string_matches_arduinojson);
  RUN_TEST(test_members_join_sections);
  RUN_TEST(test_nested_containers_and_finish);
  RUN_TEST(test_root_array_and_second_root);
  RUN_TEST(test_misuse_fails);
  RUN_TEST(test_depth_limit);
  RUN_TEST(test_chunk_boundaries);
  RUN_TEST(test_zero_capacity);
  RUN_TEST(test_sink_failure_stops);
  RUN_TEST(test_no_sink_fails);
  RUN_TEST(test_discard);
  RUN_TEST(test_fixture_status);
  RUN_TEST(test_fixture_memory);
  RUN_TEST(test_fixture_devices);
  RUN_TEST(test_fixture_plugins_state);
  RUN_TEST(test_fixture_board_pins);
  RUN_TEST(test_fixture_onewire_sensors);
  RUN_TEST(test_array_element_devices);
  RUN_TEST(test_array_element_tricky_text);
  RUN_TEST(test_array_element_bad_text);
  RUN_TEST(test_member_span);
  RUN_TEST(test_member);
  RUN_TEST(test_root_scan_page_body);
  RUN_TEST(test_root_scan_skips_nested);
  RUN_TEST(test_root_scan_partial);
  RUN_TEST(test_root_scan_kinds);
  RUN_TEST(test_root_scan_bad_text);
  return UNITY_END();
}
