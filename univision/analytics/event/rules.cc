#include "univision/analytics/analytics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

#include <yaml-cpp/yaml.h>

namespace uniice::vision::analytics {
namespace {

void Require(bool ok, const char* message) {
  if (!ok) throw std::invalid_argument(message);
}

uint64_t Nanoseconds(const YAML::Node& ms) {
  const auto value = ms.as<uint64_t>();
  Require(value <= std::numeric_limits<uint64_t>::max() / 1000000, "invalid ms");
  return value * 1000000;
}

double Side(Point a, Point b, Point p) {
  return (double(b.x) - a.x) * (double(p.y) - a.y) -
         (double(b.y) - a.y) * (double(p.x) - a.x);
}

std::vector<Point> Points(const YAML::Node& node, bool line) {
  Require(node.IsSequence() && (line ? node.size() == 2 : node.size() >= 3),
          "expected line or polygon");
  std::vector<Point> points;
  for (const auto& pair : node) {
    Require(pair.IsSequence() && pair.size() == 2, "expected [x,y]");
    Point p{pair[0].as<float>(), pair[1].as<float>()};
    Require(std::isfinite(p.x) && std::isfinite(p.y), "invalid point");
    points.push_back(p);
  }
  double area = 0;
  Point previous = points.back();
  for (auto p : points) {
    Require(p.x != previous.x || p.y != previous.y, "zero edge");
    area += Side({}, previous, p);
    previous = p;
  }
  Require(line || area != 0, "degenerate polygon");
  return points;
}

// 射线奇偶法，边界算区域内。
bool Inside(const std::vector<Point>& polygon, Point p) {
  bool inside = false;
  Point a = polygon.back();
  for (Point b : polygon) {
    const double side = Side(a, b, p);
    if (side == 0 && p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) &&
        p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y)) return true;
    if ((a.y > p.y) != (b.y > p.y) && (side > 0) == (b.y > a.y)) inside = !inside;
    a = b;
  }
  return inside;
}

struct Memory {
  std::optional<uint64_t> entered;
  std::optional<Point> previous;
  bool exited = false;
};

struct Condition {
  std::string type;
  std::vector<Point> points;
  std::string direction;
  uint64_t threshold = 0;

  bool Evaluate(const Track* track, size_t count, uint64_t now, Memory& mem) const {
    if (type == "object_count") return count >= threshold;
    if (type == "object_lost") return track->state == State::kLost;
    if (type == "object_disappear") return track->state == State::kRemoved;
    if (track->state != State::kActive) {
      mem = {};
      return false;
    }
    if (type == "object_appear") return true;
    const Point p = track->trajectory.back();
    if (type == "line_crossing") {
      // 触线保留上一侧，穿过有限线段才触发。正向表示叉积由负变正。
      const Point a = points[0], b = points[1];
      const double side = Side(a, b, p);
      if (side == 0) return false;
      auto previous = std::exchange(mem.previous, p);
      return previous && Side(a, b, *previous) * side < 0 &&
             Side(*previous, p, a) * Side(*previous, p, b) <= 0 &&
             (direction == "both" || (direction == "positive") == (side > 0));
    }
    if (!Inside(points, p)) {
      if (mem.entered) mem.exited = true;
      mem.entered.reset();
      return type == "region_exit" && mem.exited;
    }
    mem.exited = false;
    if (!mem.entered) mem.entered = now;
    return type != "region_exit" && now - *mem.entered >= threshold;
  }
};

struct Gate {
  std::vector<Memory> memory;
  uint32_t hits = 0;
  std::optional<uint64_t> last;
};

struct Rule {
  uint64_t id;
  std::string name;
  std::optional<uint32_t> source;
  bool all = true;
  std::set<int> classes;
  float score = 0;
  std::vector<Condition> conditions;
  bool per_track = false;
  uint32_t frames = 1;
  uint64_t cooldown = 0;
  std::map<uint64_t, Gate> gates;

  bool Selected(const Track& track) const {
    return track.box.score >= score &&
           (classes.empty() || classes.count(track.box.class_id));
  }

  void Check(const core::FrameKey& key, const Track* track, size_t count,
             std::vector<Event>& events) {
    const uint64_t target = track ? track->id : 0;
    auto& gate = gates[target];
    gate.memory.resize(conditions.size());
    // 1. 所有条件都需要推进独立状态，不能用短路求值。
    bool hit = all;
    for (size_t i = 0; i < conditions.size(); ++i) {
      bool value = conditions[i].Evaluate(track, count, key.timestamp_ns, gate.memory[i]);
      hit = all ? hit && value : hit || value;
    }
    // 2. 持续命中达到阈值时只检查一次冷却。解除后再武装。
    if (!hit || (track && !Selected(*track))) {
      gate.hits = 0;
      return;
    }
    if (gate.hits == frames || ++gate.hits < frames) return;
    if (gate.last && key.timestamp_ns - *gate.last < cooldown) return;
    gate.last = key.timestamp_ns;
    events.push_back({key, id, target, name});
  }

  void Apply(const core::FrameKey& key, Result& result) {
    if (source && *source != key.camera_id) return;
    const auto count = std::count_if(result.tracks.begin(), result.tracks.end(),
                                    [&](const Track& t) {
      return t.state == State::kActive && Selected(t);
    });
    if (!per_track) {
      Check(key, nullptr, count, result.events);
      return;
    }
    for (const auto& t : result.tracks) {
      Check(key, &t, count, result.events);
      if (t.state == State::kRemoved) gates.erase(t.id);
    }
  }
};

void AddCondition(const YAML::Node& root, const YAML::Node& item, Rule& rule) {
  Condition c;
  c.type = item["type"].as<std::string>();
  if (c.type == "class_filter") {
    Require(item["classes"].IsSequence() && item["classes"].size(), "empty classes");
    for (auto label : item["classes"]) {
      const auto alias = root["classes"];
      const auto name = label.as<std::string>();
      const int id = alias && alias[name] ? alias[name].as<int>() : label.as<int>();
      Require(id >= 0, "negative class");
      rule.classes.insert(id);
    }
    return;
  }
  if (c.type == "confidence") {
    rule.score = item["minimum"].as<float>();
    Require(rule.score >= 0 && rule.score <= 1, "invalid confidence");
    return;
  }
  if (c.type == "object_count") {
    c.threshold = item["minimum"].as<uint32_t>();
    Require(c.threshold > 0, "invalid count");
  } else if (c.type == "region_enter" || c.type == "region_exit" ||
             c.type == "region_stay") {
    c.points = Points(root["regions"][item["region"].as<std::string>()], false);
    if (c.type == "region_stay") c.threshold = Nanoseconds(item["duration_ms"]);
  } else if (c.type == "line_crossing") {
    c.points = Points(item["line"], true);
    c.direction = item["direction"] ? item["direction"].as<std::string>() : "both";
    Require(c.direction == "both" || c.direction == "positive" ||
            c.direction == "negative", "invalid direction");
    Require(rule.frames == 1, "crossing is instantaneous");
  } else if (c.type == "object_disappear") {
    Require(rule.frames == 1, "disappearance is instantaneous");
  } else {
    Require(c.type == "object_lost" || c.type == "object_appear", "unknown rule");
  }
  if (c.type != "object_count") rule.per_track = true;
  rule.conditions.push_back(std::move(c));
}

std::vector<Rule> Parse(const YAML::Node& root) {
  Require(root["events"].IsSequence(), "expected events");
  std::vector<Rule> rules;
  std::set<uint64_t> ids;
  for (const auto& event : root["events"]) {
    Rule rule;
    rule.id = event["id"].as<uint64_t>();
    Require(ids.insert(rule.id).second, "duplicate event id");
    if (event["enabled"] && !event["enabled"].as<bool>()) continue;
    rule.name = event["name"].as<std::string>();
    Require(!rule.name.empty(), "empty event name");
    if (event["source"]) {
      const auto source = event["source"].as<std::string>();
      const auto sources = root["sources"];
      rule.source = sources && sources[source] ? sources[source].as<uint32_t>()
                                               : event["source"].as<uint32_t>();
    }
    const auto trigger = event["trigger"];
    if (trigger) {
      Require(trigger.IsMap(), "invalid trigger");
      if (trigger["mode"]) Require(trigger["mode"].as<std::string>() == "rising_edge",
                                   "unsupported mode");
      if (trigger["cooldown_ms"]) rule.cooldown = Nanoseconds(trigger["cooldown_ms"]);
      if (trigger["consecutive_frames"]) {
        rule.frames = trigger["consecutive_frames"].as<uint32_t>();
        Require(rule.frames > 0, "invalid consecutive_frames");
      }
    }
    const auto conditions = event["conditions"];
    const auto op = conditions["operator"].as<std::string>();
    Require(op == "AND" || op == "OR", "invalid operator");
    rule.all = op == "AND";
    Require(conditions["rules"].IsSequence(), "expected rules");
    for (const auto& item : conditions["rules"]) AddCondition(root, item, rule);
    Require(!rule.conditions.empty(), "missing event predicate");
    rules.push_back(std::move(rule));
  }
  return rules;
}

}  // namespace

struct Engine::Impl {
  std::unique_ptr<ITracker> tracker;
  Regions regions;
  std::vector<Rule> rules;
  std::optional<core::FrameKey> previous;
};

Engine::Engine(const std::string& yaml, uint32_t max_missing)
    : impl_(std::make_unique<Impl>()) {
  impl_->tracker = MakeByteTracker(max_missing);
  try {
    const auto root = YAML::Load(yaml);
    impl_->rules = Parse(root);
    // 越线线段沿用已经验证过的原图坐标。
    for (const auto& rule : impl_->rules) {
      for (const auto& condition : rule.conditions) {
        if (condition.type == "line_crossing") {
          impl_->regions.push_back(condition.points);
        }
      }
    }
    const auto regions = root["regions"];
    if (regions) {
      Require(regions.IsMap(), "expected named regions");
      for (const auto& region : regions) {
        impl_->regions.push_back(Points(region.second, false));
      }
    }
  } catch (const YAML::Exception&) {
    throw std::invalid_argument("invalid event configuration");
  }
}

Engine::~Engine() = default;

const Regions& Engine::regions() const { return impl_->regions; }

void Engine::Reset() {
  impl_->tracker->Reset();
  impl_->previous.reset();
  for (auto& rule : impl_->rules) rule.gates.clear();
}

Result Engine::Update(const core::FrameKey& key,
                      const std::vector<core::Detection>& boxes) {
  Result result = impl_->tracker->Update(key, boxes);
  if (!result.accepted) return result;
  const auto& previous = impl_->previous;
  for (auto& rule : impl_->rules) {
    if (previous && previous->session_id != key.session_id) {
      rule.gates.clear();
    } else if (previous && key.sequence - previous->sequence > 1) {
      // 跳帧打断连续确认与滞留计时，保留已触发状态和冷却。
      for (auto& entry : rule.gates) {
        auto& gate = entry.second;
        gate.memory.clear();
        if (gate.hits < rule.frames) gate.hits = 0;
      }
    }
    rule.Apply(key, result);
  }
  impl_->previous = key;
  return result;
}

}  // namespace uniice::vision::analytics
