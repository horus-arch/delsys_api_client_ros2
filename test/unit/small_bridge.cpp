/**
 * @file small_bridge.cpp
 * @brief A program that plays the bridge of delsys_api_client in the tests of the node.
 *
 * It has one Avanti sensor, which lies flat and has the number 1. A person pairs one with the
 * number 2, but none with another number. The messages: src/connection/messages.hpp of delsys_api_client.
 *
 * Two environment variables let it fail, each with a time in s after its start:
 * SMALL_BRIDGE_ENDS_AFTER ends the program, SMALL_BRIDGE_SILENT_AFTER ends only its data.
 */

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <string>
#include <vector>

namespace
{

using Bytes = std::vector<std::uint8_t>;
using std::chrono::steady_clock;

constexpr std::uint32_t kVersion = 6;  /**< of the messages */
constexpr double kInterval = 0.0135;   /**< between two radio frames [s] */
constexpr std::uint32_t kEmg = 17;     /**< values of the EMG in one */
constexpr std::uint32_t kInertial = 2; /**< the same of the inertial sensor */

/** @brief The kinds of messages that this program needs. */
enum Kind : std::uint8_t
{
  HELLO = 1,
  BASE = 2,
  READY = 3,
  DONE = 4,
  FRAME = 6,
  PAIRED = 9,
  CONNECT = 65,
  PREPARE = 66,
  START = 67,
  STOP = 68,
  PAIR = 69,
  CANCEL_PAIR = 70,
};

/** @brief Writes one message. */
class Written
{
public:
  explicit Written(Kind kind) { byte(kind); }

  Written & byte(std::uint8_t value)
  {
    values_.push_back(value);
    return *this;
  }

  Written & number(std::uint32_t value) { return raw(&value, sizeof(value)); }

  Written & real(double value) { return raw(&value, sizeof(value)); }

  Written & text(const std::string & value)
  {
    number(static_cast<std::uint32_t>(value.size()));
    return raw(value.data(), value.size());
  }

  /** @brief Sends it, after its length. */
  void send(int socket) const
  {
    const auto length = static_cast<std::uint32_t>(values_.size());
    Bytes all(sizeof(length));
    std::memcpy(all.data(), &length, sizeof(length)); /* this computer is little-endian too */
    all.insert(all.end(), values_.begin(), values_.end());
    static_cast<void>(::send(socket, all.data(), all.size(), MSG_NOSIGNAL));
  }

private:
  Written & raw(const void * data, std::size_t size)
  {
    const auto * const begin = static_cast<const std::uint8_t *>(data);
    values_.insert(values_.end(), begin, begin + size);
    return *this;
  }

  Bytes values_;
};

/** @brief Reads when something must fail: the variable, or never. */
steady_clock::time_point timeOf(const char * variable)
{
  const char * const text = std::getenv(variable);
  return text == nullptr ? steady_clock::time_point::max()
                         : steady_clock::now() + std::chrono::seconds(std::atoi(text));
}

/** @brief The bridge. */
class Bridge
{
public:
  explicit Bridge(int socket) : socket_(socket) {}

  /** @brief Answers until the library is gone. */
  void run()
  {
    Written(HELLO).number(kVersion).text("8.0").send(socket_);
    steady_clock::time_point next = steady_clock::now();
    while (receive() && steady_clock::now() < end_) {
      std::uint32_t length = 0;
      while (bytes_.size() >= sizeof(length)) {
        std::memcpy(&length, bytes_.data(), sizeof(length));
        if (bytes_.size() < sizeof(length) + length) {
          break;
        }
        answer(static_cast<Kind>(bytes_[sizeof(length)]), bytes_.data() + sizeof(length) + 1);
        bytes_.erase(bytes_.begin(), bytes_.begin() + sizeof(length) + length);
      }
      if (steady_clock::now() >= next) {
        next += std::chrono::duration_cast<steady_clock::duration>(
          std::chrono::duration<double>(kInterval));
        sendFrame();
      }
    }
  }

private:
  /** @brief Waits up to 1 ms for bytes. */
  bool receive()
  {
    pollfd waits{socket_, POLLIN, 0};
    if (poll(&waits, 1, 1) <= 0) {
      return true;
    }
    Bytes part(4096);
    const ssize_t size = ::recv(socket_, part.data(), part.size(), 0);
    if (size > 0) {
      bytes_.insert(bytes_.end(), part.begin(), part.begin() + size);
    }
    return size > 0;
  }

  void answer(Kind kind, const std::uint8_t * values)
  {
    switch (kind) {
      case CONNECT:
        Written(BASE)
          .text("2.9.7.0")
          .text("Trigno Centro")
          .text("C-42")
          .byte(1)
          .number(1)
          .number(1)
          .text("Avanti")
          .text("S-1")
          .text(kMode)
          .number(1)
          .text(kMode)
          .send(socket_);
        break;
      case PREPARE:
        sendReady();
        break;
      case START:
      case STOP:
        is_on_ = kind == START;
        Written(DONE).send(socket_);
        break;
      case PAIR:
        if (values[0] == 2) {
          Written(PAIRED).byte(1).send(socket_);
        }
        break;
      case CANCEL_PAIR:
        Written(PAIRED).byte(0).send(socket_);
        break;
      default:
        break;
    }
  }

  void sendReady() const
  {
    Written ready(READY);
    ready.number(1).number(1).text(kMode).number(7);
    ready.text("EMG 1").text("EMG").text("Volts").real(kEmg / kInterval).real(kInterval).byte(1);
    for (const char * const name : {"ACC X", "ACC Y", "ACC Z", "GYRO X", "GYRO Y", "GYRO Z"}) {
      const bool is_acceleration = name[0] == 'A';
      ready.text(name).text(is_acceleration ? "ACC" : "GYRO");
      ready.text(is_acceleration ? "G" : "Deg_S")
        .real(kInertial / kInterval)
        .real(kInterval)
        .byte(1);
    }
    ready.number(0).send(socket_); /* no analog input */
  }

  void sendFrame()
  {
    if (!is_on_ || steady_clock::now() >= silent_) {
      return;
    }
    time_ += kInterval;
    Written frame(FRAME);
    frame.number(7);
    add(frame, kEmg, 1e-6);
    for (const double value : {0.0, 0.0, 1.0, 0.0, 0.0, 0.0}) {
      add(frame, kInertial, value);
    }
    frame.send(socket_);
  }

  /** @brief Adds a channel, with the same value all the time. */
  void add(Written & frame, std::uint32_t count, double value) const
  {
    frame.real(time_).number(count);
    for (std::uint32_t i = 0; i < count; ++i) {
      frame.real(value);
    }
  }

  static constexpr const char * kMode =
    "EMG raw (1259 Hz), ACC 16g (148 Hz), GYRO 2000 dps (148 Hz), +/-11mv, 20-450Hz";

  int socket_;
  Bytes bytes_;
  bool is_on_{false};
  double time_{5.0};
  steady_clock::time_point end_ = timeOf("SMALL_BRIDGE_ENDS_AFTER");
  steady_clock::time_point silent_ = timeOf("SMALL_BRIDGE_SILENT_AFTER");
};

}  // namespace

/** @brief Connects to the socket file on its command line. */
int main(int argc, char ** argv)
{
  if (argc != 2) {
    return 2;
  }
  const std::string name = argv[1];
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  std::copy(name.begin(), name.end(), std::begin(address.sun_path));
  const int socket = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (connect(socket, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) {
    return 1;
  }
  Bridge(socket).run();
  return 0;
}
