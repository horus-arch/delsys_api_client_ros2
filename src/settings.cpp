/**
 * @file settings.cpp
 * @brief From the parameters of the node to the settings of the library.
 */

#include "delsys_api_client_ros2/settings.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <set>

namespace delsys_api_client_ros2
{

namespace trigno = delsys_api_client;

namespace
{

/**
 * @brief Turns a time of the parameters into one of the library.
 * @param seconds The time [s].
 * @return The time, rounded.
 */
std::chrono::milliseconds timeOf(double seconds)
{
  return std::chrono::round<std::chrono::milliseconds>(std::chrono::duration<double>(seconds));
}

/**
 * @brief Finds the filter for a word of the parameters.
 * @param name vqf, complementary or none: the declaration of the parameters allows no other one.
 * @return The filter.
 */
trigno::Filter filterOf(const std::string & name)
{
  if (name == "none") {
    return trigno::Filter::NONE;
  }
  return name == "complementary" ? trigno::Filter::COMPLEMENTARY : trigno::Filter::VQF;
}

/**
 * @brief Counts the channels of a sensor that measure something.
 * @param sensor The sensor.
 * @param kind What they measure.
 * @return How many they are.
 */
std::size_t count(const trigno::SensorInfo & sensor, trigno::ChannelKind kind)
{
  return static_cast<std::size_t>(std::count_if(
    sensor.channels.begin(), sensor.channels.end(),
    [kind](const trigno::ChannelInfo & channel) { return channel.kind == kind; }));
}

}  // namespace

trigno::Settings settingsOf(const delsys_api::Params & params)
{
  trigno::Settings settings; /* what is not a parameter keeps the default of the library */
  settings.api_folder = params.api_folder;
  settings.key_file = params.key_file;
  settings.license_file = params.license_file;
  for (const std::string & name : params.sensors) {
    trigno::SensorSettings & sensor = settings.sensors.emplace_back();
    sensor.name = name;
    sensor.number = static_cast<int>(params.sensors_map.at(name).number);
    sensor.mode = params.sensors_map.at(name).mode;
  }
  settings.connect_timeout = timeOf(params.connect_timeout);
  settings.lost_timeout = timeOf(params.lost_timeout);
  settings.critical = params.critical;
  settings.time_source =
    params.time_source == "arrival" ? trigno::TimeSource::ARRIVAL : trigno::TimeSource::ESTIMATE;

  settings.inertial = params.publish_inertial;
  settings.filter = filterOf(params.filter);
  settings.magnetometer = params.magnetometer;
  settings.calibration_duration = timeOf(params.calibration_duration);
  return settings;
}

std::vector<std::vector<std::string>> channelNames(const delsys_api::Params & params)
{
  std::vector<std::vector<std::string>> all;
  for (const std::string & name : params.sensors) {
    std::vector<std::string> names = params.sensors_map.at(name).muscles;
    for (std::size_t i = 0; i < names.size(); ++i) {
      if (names[i].empty()) {
        names[i] = names.size() == 1 ? name : name + "_" + std::to_string(i + 1);
      }
    }
    all.push_back(names);
  }
  return all;
}

std::string problemOf(const delsys_api::Params & params, const trigno::BaseInfo & info)
{
  using trigno::ChannelKind;
  const std::vector<std::vector<std::string>> names = channelNames(params);
  std::set<std::string> known;
  for (std::size_t i = 0; i < info.sensors.size(); ++i) {
    const trigno::SensorInfo & sensor = info.sensors[i];
    if (!sensor.is_on) {
      continue; /* it is not critical, or connect() had failed */
    }
    const std::string mode = sensor.name + " in the mode \"" + sensor.mode + "\"";
    const std::size_t emg = count(sensor, ChannelKind::EMG);
    const bool is_inertial =
      count(sensor, ChannelKind::ACCELERATION) + count(sensor, ChannelKind::ANGULAR_VELOCITY) > 0;
    if (emg == 0) {
      if (is_inertial && params.publish_inertial) {
        continue;
      }
      return mode + " gives nothing that this node publishes. Choose another mode.";
    }
    if (names.at(i).size() != emg) {
      return mode + " has " + std::to_string(emg) + " EMG channels, and its `muscles` has " +
             std::to_string(names[i].size()) + ". Write one for each channel.";
    }
    for (const std::string & name : names[i]) {
      if (!known.insert(name).second) {
        return "Two EMG channels have the name " + name + ".";
      }
    }
  }
  return "";
}

}  // namespace delsys_api_client_ros2
