#include "univision/analytics/event/rules.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <yaml-cpp/yaml.h>

#include "univision/analytics/tracking/validation.h"

namespace uniice::vision::analytics {
namespace {

void Require(bool ok, const char* message) {
  if (!ok) throw std::invalid_argument(message);
}

// 固定结构只允许已知字段。别名表由用户命名，仍需检查重名。
void CheckKeys(const YAML::Node& node,
               std::initializer_list<std::string_view> allowed = {}) {
  Require(node.IsMap(), "expected event mapping");
  std::set<std::string> seen;
  for (const auto& entry : node) {
    Require(entry.first.IsScalar(), "expected scalar event key");
    const auto& key = entry.first.Scalar();
    Require(!key.empty() && seen.insert(key).second, "empty or duplicate event key");
    Require(allowed.size() == 0 ||
                std::find(allowed.begin(), allowed.end(), key) != allowed.end(),
            "unknown event key");
  }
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

// 单目标空间规则与区域计数必须使用同一个原图观测点。
Point Position(const Track& track) {
  if (!track.trajectory.empty()) return track.trajectory.back();
  const auto& box = track.box;
  return {box.x + box.width / 2, box.y + box.height / 2};
}

struct Memory {
  std::optional<uint64_t> entered;
  std::optional<Point> previous;
  int last_side = 0;
  bool touched = false;
  bool exited = false;
};

struct Condition {
  std::string type;
  std::vector<Point> points;
  std::string direction;
  uint64_t threshold = 0;
  bool count_met = false;  // 仅 object_count 使用，每帧在遍历目标前刷新。

  bool Crossed(Point p, Memory& mem) const {
    const Point a = points[0], b = points[1];
    const double side = Side(a, b, p);
    const auto previous = std::exchange(mem.previous, p);
    if (side == 0) {
      // 1. 落在延长线上不算触线。连续共线点按实际走过的区间判断。
      const Point start = previous && Side(a, b, *previous) == 0 ? *previous : p;
      auto overlaps = [](float a, float b, float x, float y) {
        return std::min(a, b) <= std::max(x, y) &&
               std::max(a, b) >= std::min(x, y);
      };
      mem.touched |= overlaps(a.x, b.x, start.x, p.x) &&
                     overlaps(a.y, b.y, start.y, p.y);
      return false;
    }
    // 2. 直接跨越时检查运动线段与界线相交；触线后离开时使用真实接触记录。
    const int prior_side = std::exchange(mem.last_side, side > 0 ? 1 : -1);
    const bool touched = std::exchange(mem.touched, false);
    if (!previous || prior_side * side >= 0) return false;
    const bool intersects = Side(a, b, *previous) == 0
                                ? touched
                                : Side(*previous, p, a) * Side(*previous, p, b) <= 0;
    return intersects &&
           (direction == "both" || (direction == "positive") == (side > 0));
  }

  bool Evaluate(const Track* track, uint64_t now, Memory& mem) const {
    if (type == "object_count") return count_met;
    if (type == "object_lost") return track->state == State::kLost;
    if (type == "object_disappear") return track->state == State::kRemoved;
    if (track->state != State::kActive) {
      mem = {};
      return false;
    }
    if (type == "object_appear") return true;
    const Point p = Position(*track);
    if (type == "line_crossing") return Crossed(p, mem);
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
  uint8_t event_type = 0;
  uint8_t severity = 0;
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

  void OnGap(uint64_t previous_ns) {
    for (auto& entry : gates) {
      auto& gate = entry.second;
      if (gate.hits < frames) gate.hits = 0;
      for (size_t i = 0; i < gate.memory.size(); ++i) {
        auto& mem = gate.memory[i];
        const auto& condition = conditions[i];
        // 已确认的滞留仍需观测到离开才解除，未确认的计时不能跨过缺帧。
        if (gate.hits == frames && condition.type == "region_stay" &&
            mem.entered && previous_ns - *mem.entered >= condition.threshold) {
          continue;
        }
        mem = {};
      }
    }
  }

  void Check(const core::FrameKey& key, const Track* track,
             std::vector<Event>& events) {
    const uint64_t target = track ? track->id : 0;
    auto& gate = gates[target];
    // 1. 先筛选轨迹。不合格观测打断空间和时序状态，保留上次触发时间。
    if (track && !Selected(*track)) {
      gate.memory.clear();
      gate.hits = 0;
      return;
    }
    gate.memory.resize(conditions.size());
    // 2. 分别计算本帧命中和去掉瞬时越线后的持续命中。
    bool hit = all;
    bool sustained = all;
    for (size_t i = 0; i < conditions.size(); ++i) {
      bool value = conditions[i].Evaluate(track, key.timestamp_ns, gate.memory[i]);
      hit = all ? hit && value : hit || value;
      if (conditions[i].type == "line_crossing") value = false;
      sustained = all ? sustained && value : sustained || value;
    }
    // 3. 相邻帧可能发生独立的反向越线。瞬时命中只受冷却限制，不锁存。
    if (!sustained) {
      gate.hits = 0;
      if (!hit) return;
    } else if (gate.hits == frames || ++gate.hits < frames) {
      return;
    }
    if (gate.last && key.timestamp_ns - *gate.last < cooldown) return;
    gate.last = key.timestamp_ns;
    // 4. 直接保存触发时的目标信息，避免发布端再次扫描全部轨迹。
    events.push_back({key, id, target, name, event_type, severity,
                      track ? track->box.class_id : -1,
                      track ? track->box.score : 0.f, {}});
  }

  bool MeetsCount(const Condition& condition, const std::vector<Track>& tracks) const {
    uint64_t count = 0;
    for (const auto& track : tracks) {
      if (track.state != State::kActive || !Selected(track)) continue;
      if (!condition.points.empty() && !Inside(condition.points, Position(track))) continue;
      if (++count >= condition.threshold) return true;
    }
    return false;
  }

  void Apply(const core::FrameKey& key, Result& result) {
    if (source && *source != key.camera_id) return;
    // 1. 每个计数条件每帧只计算一次，组合规则逐目标判断时复用结果。
    for (auto& condition : conditions) {
      if (condition.type == "object_count") {
        condition.count_met = MeetsCount(condition, result.tracks);
      }
    }
    // 2. 纯计数共享一个触发状态，含目标条件时仍按轨迹独立确认。
    if (!per_track) {
      Check(key, nullptr, result.events);
      return;
    }
    for (const auto& t : result.tracks) {
      Check(key, &t, result.events);
      if (t.state == State::kRemoved) gates.erase(t.id);
    }
  }
};

void AddCondition(const YAML::Node& root, const YAML::Node& item, Rule& rule) {
  Condition c;
  c.type = item["type"].as<std::string>();
  if (c.type == "class_filter") {
    CheckKeys(item, {"type", "classes"});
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
    CheckKeys(item, {"type", "minimum"});
    rule.score = item["minimum"].as<float>();
    Require(rule.score >= 0 && rule.score <= 1, "invalid confidence");
    return;
  }
  if (c.type == "object_count") {
    CheckKeys(item, {"type", "minimum", "region"});
    if (const auto region = item["region"]) {
      Require(region.IsScalar() && !region.Scalar().empty(), "invalid count region");
      c.points = Points(root["regions"][region.Scalar()], false);
    }
    c.threshold = item["minimum"].as<uint32_t>();
    Require(c.threshold > 0, "invalid count");
  } else if (c.type == "region_enter" || c.type == "region_exit" ||
             c.type == "region_stay") {
    c.points = Points(root["regions"][item["region"].as<std::string>()], false);
    if (c.type == "region_stay") {
      CheckKeys(item, {"type", "region", "duration_ms"});
      c.threshold = Nanoseconds(item["duration_ms"]);
    } else {
      CheckKeys(item, {"type", "region"});
    }
  } else if (c.type == "line_crossing") {
    CheckKeys(item, {"type", "line", "direction"});
    c.points = Points(item["line"], true);
    c.direction = item["direction"] ? item["direction"].as<std::string>() : "both";
    Require(c.direction == "both" || c.direction == "positive" ||
            c.direction == "negative", "invalid direction");
    Require(rule.frames == 1, "crossing is instantaneous");
  } else if (c.type == "object_disappear") {
    CheckKeys(item, {"type"});
    Require(rule.frames == 1, "disappearance is instantaneous");
  } else {
    CheckKeys(item, {"type"});
    Require(c.type == "object_lost" || c.type == "object_appear", "unknown rule");
  }
  if (c.type != "object_count") rule.per_track = true;
  rule.conditions.push_back(std::move(c));
}

uint8_t EventCode(const YAML::Node& node) {
  if (!node) return 0;
  const int value = node.as<int>();
  Require(value >= 0 && value <= 255, "event code outside uint8 range");
  return static_cast<uint8_t>(value);
}

std::vector<Rule> Parse(const YAML::Node& root) {
  CheckKeys(root, {"sources", "classes", "regions", "events"});
  for (const auto* key : {"sources", "classes", "regions"}) {
    if (root[key]) CheckKeys(root[key]);
  }
  Require(root["events"].IsSequence(), "expected events");
  std::vector<Rule> rules;
  std::set<uint64_t> ids;
  for (const auto& event : root["events"]) {
    CheckKeys(event, {"id", "name", "enabled", "source", "event_type",
                      "severity", "conditions", "trigger"});
    Rule rule;
    rule.id = event["id"].as<uint64_t>();
    Require(ids.insert(rule.id).second, "duplicate event id");
    if (event["enabled"] && !event["enabled"].as<bool>()) continue;
    rule.name = event["name"].as<std::string>();
    Require(!rule.name.empty(), "empty event name");
    rule.event_type = EventCode(event["event_type"]);
    rule.severity = EventCode(event["severity"]);
    if (event["source"]) {
      const auto source = event["source"].as<std::string>();
      const auto sources = root["sources"];
      rule.source = sources && sources[source] ? sources[source].as<uint32_t>()
                                               : event["source"].as<uint32_t>();
    }
    const auto trigger = event["trigger"];
    if (trigger) {
      CheckKeys(trigger, {"mode", "cooldown_ms", "consecutive_frames"});
      if (trigger["mode"]) Require(trigger["mode"].as<std::string>() == "rising_edge",
                                   "unsupported mode");
      if (trigger["cooldown_ms"]) rule.cooldown = Nanoseconds(trigger["cooldown_ms"]);
      if (trigger["consecutive_frames"]) {
        rule.frames = trigger["consecutive_frames"].as<uint32_t>();
        Require(rule.frames > 0, "invalid consecutive_frames");
      }
    }
    const auto conditions = event["conditions"];
    CheckKeys(conditions, {"operator", "rules"});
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

struct EventRules::Impl {
  Regions regions;
  std::map<int, std::string> labels;
  std::vector<Rule> rules;
  std::optional<core::FrameKey> previous;
};

EventRules::EventRules(const std::string& yaml)
    : impl_(std::make_unique<Impl>()) {
  try {
    const auto root = YAML::Load(yaml);
    impl_->rules = Parse(root);
    if (const auto classes = root["classes"]) {
      Require(classes.IsMap(), "expected named classes");
      for (const auto& entry : classes) {
        const auto name = entry.first.as<std::string>();
        const int id = entry.second.as<int>();
        Require(!name.empty() && id >= 0, "invalid class alias");
        impl_->labels.emplace(id, name);
      }
    }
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

EventRules::~EventRules() = default;

const Regions& EventRules::regions() const { return impl_->regions; }

void EventRules::Reset() {
  impl_->previous.reset();
  for (auto& rule : impl_->rules) rule.gates.clear();
}

Result EventRules::Update(const core::FrameKey& key,
                          std::vector<Track> tracks) {
  // 1. 整帧预检。即使来自更新的会话，非法输入也不能清空旧会话。
  const auto& previous = impl_->previous;
  if (previous && !internal::Advances(*previous, key)) return {};
  std::set<uint64_t> ids;
  for (const auto& track : tracks) {
    if (track.id == 0 || !ids.insert(track.id).second ||
        !internal::ValidBox(track.box)) return {};
    if (track.state != State::kActive && track.state != State::kLost &&
        track.state != State::kRemoved) return {};
    if (!track.trajectory.empty()) {
      const Point point = track.trajectory.back();
      if (!std::isfinite(point.x) || !std::isfinite(point.y)) return {};
    }
  }

  // 2. 输入是完整快照。缺席目标的历史不能跨帧继承，也不推断为消失。
  Result result{true, std::move(tracks), {}};
  for (auto& rule : impl_->rules) {
    if (previous && previous->session_id != key.session_id) {
      rule.gates.clear();
    } else if (previous && key.sequence - previous->sequence > 1) {
      rule.OnGap(previous->timestamp_ns);
    }
    if (rule.per_track) {
      for (auto it = rule.gates.begin(); it != rule.gates.end();) {
        if (ids.count(it->first)) {
          ++it;
        } else {
          it = rule.gates.erase(it);
        }
      }
    }
    rule.Apply(key, result);
  }
  // 3. 规则均处理完毕后提交帧号，补全事件类别名。
  for (auto& event : result.events) {
    if (!event.track_id) continue;
    const auto label = impl_->labels.find(event.class_id);
    event.class_name = label == impl_->labels.end()
                           ? std::to_string(event.class_id) : label->second;
  }
  impl_->previous = key;
  return result;
}

}  // namespace uniice::vision::analytics
