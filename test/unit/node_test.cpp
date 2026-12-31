/**
 * @file node_test.cpp
 * @brief The node without a base, and with small_bridge.cpp, a program that plays one.
 */

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "delsys_api_client_ros2/delsys_api_node.hpp"
#include <lifecycle_msgs/msg/state.hpp>

namespace delsys_api_client_ros2::test
{
namespace
{

using human_msgs::msg::EmgArray;
using human_msgs::msg::InertialSensorArray;
using lifecycle_msgs::msg::State;
using Trigger = std_srvs::srv::Trigger;
using std::chrono::milliseconds;

const rclcpp::Parameter kNothingCritical{"critical", std::vector<std::string>{"none"}};

/**
 * @brief Makes the node.
 * @param changes Parameters with another value than their default.
 * @return The node.
 */
std::shared_ptr<DelsysApiNode> makeNode(std::vector<rclcpp::Parameter> changes = {})
{
  return std::make_shared<DelsysApiNode>(
    rclcpp::NodeOptions().parameter_overrides(std::move(changes)).use_global_arguments(false));
}

/**
 * @brief Writes the parameters for the only sensor of the small bridge. It needs no key: any two
 * files do.
 * @param changes More parameters.
 * @return All of them.
 */
std::vector<rclcpp::Parameter> oneSensor(const std::vector<rclcpp::Parameter> & changes = {})
{
  std::vector<rclcpp::Parameter> parameters{
    {"api_folder", SMALL_BRIDGE_FOLDER},
    {"key_file", __FILE__},
    {"license_file", __FILE__},
    {"sensors", std::vector<std::string>{"thigh"}},
    {"thigh.number", 1},
    {"calibration_duration", 0.5}};
  parameters.insert(parameters.end(), changes.begin(), changes.end()); /* the last one counts */
  return parameters;
}

/** @brief An environment variable, which tells the next small bridges what to do. */
class Variable
{
public:
  Variable(const char * name, const char * value) : name_(name) { ::setenv(name, value, 1); }
  ~Variable() { ::unsetenv(name_); }
  Variable(const Variable &) = delete;
  Variable & operator=(const Variable &) = delete;
  Variable(Variable &&) = delete;
  Variable & operator=(Variable &&) = delete;

private:
  const char * name_;
};

/** @brief A node, and somebody who listens to it and calls its services. */
class NodeTest : public testing::Test
{
protected:
  /** @brief Uses this node. */
  void use(const std::shared_ptr<DelsysApiNode> & node)
  {
    executor_.add_node(node->get_node_base_interface());
    executor_.add_node(user_);
  }

  /** @brief Lets both nodes work for some time. */
  void spin(milliseconds duration)
  {
    const auto end = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < end) {
      executor_.spin_some(milliseconds(10));
    }
  }

  /** @brief Calls a service of the node, and waits up to 5 s for the answer. */
  Trigger::Response call(const std::string & name)
  {
    const auto client = user_->create_client<Trigger>("/delsys_api/" + name);
    EXPECT_TRUE(client->wait_for_service(std::chrono::seconds(5))) << name;
    auto answer = client->async_send_request(std::make_shared<Trigger::Request>());
    if (
      executor_.spin_until_future_complete(answer, std::chrono::seconds(5)) !=
      rclcpp::FutureReturnCode::SUCCESS) {
      ADD_FAILURE() << "no answer from " << name;
      return Trigger::Response();
    }
    return *answer.get();
  }

  const rclcpp::Node::SharedPtr user_ = std::make_shared<rclcpp::Node>("user");
  rclcpp::executors::SingleThreadedExecutor executor_;
};

/* -- Without a base ---------------------------------------------------------------------------- */

TEST_F(NodeTest, ConfigureFailsWithoutTheBridgeAndCanBeTriedAgain)
{
  const auto node = makeNode({{"api_folder", "/nothing/here"}});
  for (int i = 0; i < 2; ++i) {
    EXPECT_EQ(node->configure().id(), State::PRIMARY_STATE_UNCONFIGURED);
    EXPECT_EQ(node->count_publishers("/delsys_api/emg"), 0U) << "no data, no topic";
  }
  EXPECT_EQ(node->shutdown().id(), State::PRIMARY_STATE_FINALIZED);
}

TEST_F(NodeTest, ANewSensorGetsItsOwnParameters)
{
  const auto node = makeNode();
  const std::vector<std::string> names{"right_thigh", "arm"};
  ASSERT_TRUE(node->set_parameter({"sensors", names}).successful);
  node->configure(); /* fails: they have no numbers */
  ASSERT_TRUE(node->has_parameter("arm.number"));
  EXPECT_TRUE(node->set_parameter({"arm.segment", "right_upper_arm"}).successful);
}

TEST_F(NodeTest, ANameThatCannotBeATopicEndsConfigureAtOnce)
{
  const auto node =
    makeNode({{"sensors", std::vector<std::string>{"right leg"}}, {"publish_together", false}});
  EXPECT_EQ(node->configure().id(), State::PRIMARY_STATE_UNCONFIGURED);
  EXPECT_EQ(node->shutdown().id(), State::PRIMARY_STATE_FINALIZED);
}

TEST_F(NodeTest, AWrongValueIsRefused)
{
  EXPECT_ANY_THROW(makeNode({{"filter", "madgwick"}}));
  EXPECT_ANY_THROW(makeNode({{"connect_timeout", 30}})) << "a number without its decimal point";
  const auto node = makeNode();
  EXPECT_FALSE(node->set_parameter({"low_data", 1.5}).successful);
  EXPECT_EQ(node->get_parameter("low_data").as_double(), 0.8);
}

TEST_F(NodeTest, EachServiceSaysWhatIsMissing)
{
  const auto node = makeNode();
  use(node);
  for (const std::string name : {"calibrate_imu", "pair"}) {
    const Trigger::Response response = call(name);
    EXPECT_FALSE(response.success) << name;
    EXPECT_FALSE(response.message.empty()) << name;
  }
}

/* -- With the small bridge --------------------------------------------------------------------- */

TEST_F(NodeTest, TheStepsTurnTheDataOnAndOff)
{
  const auto node = makeNode(oneSensor());
  use(node);
  std::vector<EmgArray> emg;
  std::vector<InertialSensorArray> inertial;
  const auto emg_subscription = user_->create_subscription<EmgArray>(
    "/delsys_api/emg", 100, [&emg](const EmgArray & msg) { emg.push_back(msg); });
  const auto inertial_subscription = user_->create_subscription<InertialSensorArray>(
    "/delsys_api/inertial", 100,
    [&inertial](const InertialSensorArray & msg) { inertial.push_back(msg); });

  for (int i = 0; i < 2; ++i) { /* and all of it once more */
    ASSERT_EQ(node->configure().id(), State::PRIMARY_STATE_INACTIVE);
    EXPECT_FALSE(node->set_parameter({"low_data", 0.5}).successful) << "only configure reads it";
    emg.clear();
    spin(milliseconds(300));
    EXPECT_TRUE(emg.empty()) << "no data before activate";
    ASSERT_EQ(node->activate().id(), State::PRIMARY_STATE_ACTIVE);
    inertial.clear();
    spin(milliseconds(1000));
    ASSERT_GT(emg.size(), 40U);
    ASSERT_GT(inertial.size(), 80U);
    ASSERT_EQ(emg.back().channels.size(), 1U);
    EXPECT_EQ(emg.back().channels[0].name, "thigh");
    EXPECT_EQ(emg.back().channels[0].voltage.size(), 17U);
    EXPECT_NEAR(inertial.back().sensors.at(0).linear_acceleration.z, 9.80665, 1e-6);
    EXPECT_NEAR(inertial.back().sensors.at(0).orientation.w, 1.0, 1e-6);
    ASSERT_EQ(node->deactivate().id(), State::PRIMARY_STATE_INACTIVE);
    spin(milliseconds(100));
    emg.clear();
    spin(milliseconds(200));
    EXPECT_TRUE(emg.empty()) << "no data after deactivate";
    ASSERT_EQ(node->cleanup().id(), State::PRIMARY_STATE_UNCONFIGURED);
    EXPECT_TRUE(node->set_parameter({"low_data", 0.5}).successful);
  }
}

TEST_F(NodeTest, WithoutItsBridgeItEndsInUnconfigured)
{
  const Variable ends("SMALL_BRIDGE_ENDS_AFTER", "1");
  const auto node = makeNode(oneSensor());
  use(node);
  ASSERT_EQ(node->configure().id(), State::PRIMARY_STATE_INACTIVE);
  ASSERT_EQ(node->activate().id(), State::PRIMARY_STATE_ACTIVE);
  spin(milliseconds(3000));
  EXPECT_EQ(node->get_current_state().id(), State::PRIMARY_STATE_UNCONFIGURED);
}

TEST_F(NodeTest, ASilentBaseIsLostAfterLostTimeout)
{
  const Variable silent("SMALL_BRIDGE_SILENT_AFTER", "2");
  const auto node = makeNode(oneSensor({{"lost_timeout", 0.5}}));
  use(node);
  ASSERT_EQ(node->configure().id(), State::PRIMARY_STATE_INACTIVE);
  ASSERT_EQ(node->activate().id(), State::PRIMARY_STATE_ACTIVE);
  spin(milliseconds(1500));
  EXPECT_EQ(node->get_current_state().id(), State::PRIMARY_STATE_ACTIVE);
  spin(milliseconds(3000));
  EXPECT_EQ(node->get_current_state().id(), State::PRIMARY_STATE_UNCONFIGURED);
}

TEST_F(NodeTest, ItConnectsAgainByItself)
{
  const Variable ends("SMALL_BRIDGE_ENDS_AFTER", "2");
  const auto node = makeNode(oneSensor({kNothingCritical, {"reconnect_attempts", 1}}));
  use(node);
  int count = 0;
  const auto subscription = user_->create_subscription<EmgArray>(
    "/delsys_api/emg", 100, [&count](const EmgArray & /*msg*/) { ++count; });
  ASSERT_EQ(node->configure().id(), State::PRIMARY_STATE_INACTIVE);
  ASSERT_EQ(node->activate().id(), State::PRIMARY_STATE_ACTIVE);
  spin(milliseconds(9000)); /* it ends at least twice: the attempts count again after a success */
  EXPECT_GT(count, 250) << "one connection brings 148";
  EXPECT_EQ(node->get_current_state().id(), State::PRIMARY_STATE_ACTIVE);
}

TEST_F(NodeTest, AfterTheLastAttemptItEndsInUnconfigured)
{
  const Variable ends("SMALL_BRIDGE_ENDS_AFTER", "1");
  const auto node =
    makeNode(oneSensor({kNothingCritical, {"reconnect_attempts", 2}, {"connect_timeout", 1.0}}));
  use(node);
  ASSERT_EQ(node->configure().id(), State::PRIMARY_STATE_INACTIVE);
  ASSERT_EQ(node->activate().id(), State::PRIMARY_STATE_ACTIVE);
  const Variable deaf("SMALL_BRIDGE_ENDS_AFTER", "0"); /* for the next ones */
  spin(milliseconds(2500));
  EXPECT_EQ(node->get_current_state().id(), State::PRIMARY_STATE_ACTIVE) << "it still tries";
  spin(milliseconds(4000));
  EXPECT_EQ(node->get_current_state().id(), State::PRIMARY_STATE_UNCONFIGURED);
}

TEST_F(NodeTest, CanCalibrateInConfigure)
{
  const auto node = makeNode(oneSensor({{"calibrate_imu_at_connect", true}}));
  const auto start = std::chrono::steady_clock::now();
  ASSERT_EQ(node->configure().id(), State::PRIMARY_STATE_INACTIVE);
  EXPECT_GT(std::chrono::steady_clock::now() - start, milliseconds(500)) << "it measured";
}

TEST_F(NodeTest, ACalibrationAnswersWithTheOffsets)
{
  const auto node = makeNode(oneSensor());
  use(node);
  ASSERT_EQ(node->configure().id(), State::PRIMARY_STATE_INACTIVE);
  const Trigger::Response done = call("calibrate_imu");
  EXPECT_TRUE(done.success);
  EXPECT_EQ(done.message, "thigh 0.00 0.00 0.00 deg/s");
  const Trigger::Response refused = call("pair");
  EXPECT_FALSE(refused.success);
  EXPECT_NE(refused.message.find("cleanup"), std::string::npos) << refused.message;
}

TEST_F(NodeTest, WhatItCannotPublishEndsConfigure)
{
  auto parameters = oneSensor();
  parameters.emplace_back("thigh.muscles", std::vector<std::string>{"right_soleus", "left_soleus"});
  EXPECT_EQ(makeNode(parameters)->configure().id(), State::PRIMARY_STATE_UNCONFIGURED);
}

TEST_F(NodeTest, TheFirstSensorThatIsMissingIsPaired)
{
  const auto node = makeNode(oneSensor());
  use(node);
  const Trigger::Response complete = call("pair");
  EXPECT_FALSE(complete.success);
  EXPECT_NE(complete.message.find("already"), std::string::npos) << complete.message;

  const std::vector<std::string> names{"thigh", "shank"};
  ASSERT_TRUE(node->set_parameter({"sensors", names}).successful);
  call("pair"); /* it has no number yet, but now it has its parameters */
  ASSERT_TRUE(node->set_parameter({"shank.number", 2}).successful);
  const Trigger::Response paired = call("pair");
  EXPECT_TRUE(paired.success) << paired.message;
  EXPECT_EQ(paired.message, "A sensor is paired with the number 2.");
}

TEST_F(NodeTest, ShutdownEndsAPairingThatWaitsForAPerson)
{
  auto parameters = oneSensor();
  parameters.push_back({"thigh.number", 3}); /* nobody pairs this one */
  const auto node = makeNode(parameters);
  use(node);
  const auto client = user_->create_client<Trigger>("/delsys_api/pair");
  ASSERT_TRUE(client->wait_for_service(std::chrono::seconds(5)));
  auto answer = client->async_send_request(std::make_shared<Trigger::Request>());
  spin(milliseconds(300));
  EXPECT_EQ(node->configure().id(), State::PRIMARY_STATE_UNCONFIGURED) << "not at the same time";

  const auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(node->shutdown().id(), State::PRIMARY_STATE_FINALIZED);
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2));
  ASSERT_EQ(
    executor_.spin_until_future_complete(answer, std::chrono::seconds(5)),
    rclcpp::FutureReturnCode::SUCCESS);
  EXPECT_FALSE(answer.get()->success);
}

}  // namespace
}  // namespace delsys_api_client_ros2::test

int main(int argc, char ** argv)
{
  testing::InitGoogleTest(&argc, argv);
  rclcpp::init(argc, argv);
  const int result = RUN_ALL_TESTS();
  rclcpp::shutdown();
  return result;
}
