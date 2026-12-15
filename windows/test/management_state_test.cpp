// Tests of management_state.{h,cpp}, fed by test/fixtures/contract_cases.json
// (the cases test/contract_test.dart runs through the openvpn_flutter Dart
// code). Portable: built by MSVC with the example on Windows and by clang in
// the cpp-portable CI job (windows/test/portable).

#include "management_state.h"

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

#include "json_value.h"

namespace openvpn_flutter_windows {
namespace test {

namespace {

const std::set<std::string>& EmittedStages() {
  static const std::set<std::string> stages = [] {
    std::set<std::string> names;
    for (const JsonValue& entry :
         ContractCases()["emitted_stages"].AsArray()) {
      names.insert(entry["stage"].AsString());
    }
    return names;
  }();
  return stages;
}

}  // namespace

TEST(MapState, TranslatesEveryStateOfTheTable) {
  const auto& table = ContractCases()["management_states"].AsArray();
  ASSERT_FALSE(table.empty());
  for (const JsonValue& entry : table) {
    const std::string& state = entry["state"].AsString();
    EXPECT_EQ(MapManagementState(state),
              std::optional<std::string>(entry["stage"].AsString()))
        << state;
  }
}

TEST(MapState, GivesOnlyStagesWindowsEmits) {
  for (const JsonValue& entry :
       ContractCases()["management_states"].AsArray()) {
    const std::optional<std::string> stage =
        MapManagementState(entry["state"].AsString());
    ASSERT_TRUE(stage.has_value());
    EXPECT_EQ(EmittedStages().count(*stage), 1u) << *stage;
  }
}

// The states listed by OpenVPN 2.x's management-notes.txt for `>STATE:`.
TEST(MapState, CoversTheOpenVpn2States) {
  for (const char* state :
       {"CONNECTING", "WAIT", "AUTH", "GET_CONFIG", "ASSIGN_IP", "ADD_ROUTES",
        "CONNECTED", "RECONNECTING", "EXITING", "RESOLVE", "TCP_CONNECT",
        "AUTH_PENDING"}) {
    EXPECT_TRUE(MapManagementState(state).has_value()) << state;
  }
}

TEST(MapState, IgnoresCaseAndSurroundingSpaces) {
  const auto& variants =
      ContractCases()["management_state_variants"].AsArray();
  ASSERT_FALSE(variants.empty());
  for (const JsonValue& entry : variants) {
    const std::string& state = entry["state"].AsString();
    EXPECT_EQ(MapManagementState(state),
              std::optional<std::string>(entry["stage"].AsString()))
        << "[" << state << "]";
  }
}

TEST(MapState, UnknownStatesGiveNoStage) {
  const auto& unknown =
      ContractCases()["unknown_management_states"].AsArray();
  ASSERT_FALSE(unknown.empty());
  for (const JsonValue& entry : unknown) {
    const std::string& state = entry.AsString();
    EXPECT_EQ(MapManagementState(state), std::nullopt) << "[" << state << "]";
  }
}

TEST(StageTracker, StartsDisconnectedWithoutError) {
  const StageTracker tracker;
  EXPECT_EQ(tracker.stage(), "disconnected");
  EXPECT_EQ(tracker.last_error(), std::nullopt);
}

TEST(StageTracker, FollowsTheReferenceScenarios) {
  const auto& scenarios = ContractCases()["scenarios"].AsArray();
  ASSERT_FALSE(scenarios.empty());
  for (const JsonValue& scenario : scenarios) {
    SCOPED_TRACE(scenario["name"].AsString());
    StageTracker tracker;
    std::vector<std::string> sent;
    for (const JsonValue& event : scenario["events"].AsArray()) {
      const std::string& kind = event["event"].AsString();
      std::vector<std::string> stages;
      if (kind == "connect") {
        tracker.OnConnectRequested();
      } else if (kind == "stop") {
        stages = tracker.OnStopRequested();
      } else if (kind == "state") {
        stages = tracker.OnManagementState(event["state"].AsString(),
                                           event["message"].AsString());
      } else if (kind == "error_log") {
        tracker.OnErrorLog(event["message"].AsString());
      } else if (kind == "exit") {
        stages = tracker.OnProcessExited();
      } else {
        FAIL() << "unknown event " << kind;
      }
      sent.insert(sent.end(), stages.begin(), stages.end());
    }

    std::vector<std::string> expected;
    for (const JsonValue& stage : scenario["stages"].AsArray()) {
      expected.push_back(stage.AsString());
    }
    EXPECT_EQ(sent, expected);
    for (const std::string& stage : sent) {
      EXPECT_EQ(EmittedStages().count(stage), 1u) << stage;
    }
    if (!sent.empty()) {
      EXPECT_EQ(tracker.stage(), sent.back());
    }

    const JsonValue& last_error = scenario["last_error"];
    if (last_error.is_null()) {
      EXPECT_EQ(tracker.last_error(), std::nullopt);
    } else {
      EXPECT_EQ(tracker.last_error(),
                std::optional<std::string>(last_error.AsString()));
    }
  }
}

TEST(StageTracker, UnexpectedStopUsesTheAndroidMessage) {
  StageTracker tracker;
  tracker.OnConnectRequested();
  tracker.OnManagementState("CONNECTED", "SUCCESS");
  EXPECT_EQ(tracker.OnProcessExited(),
            (std::vector<std::string>{"error", "disconnected"}));
  EXPECT_EQ(tracker.last_error(),
            std::optional<std::string>(kUnexpectedStopError));
}

}  // namespace test
}  // namespace openvpn_flutter_windows
