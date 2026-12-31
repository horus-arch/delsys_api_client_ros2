# delsys_api_client_ros2

[![Build](https://github.com/horus-arch/delsys_api_client_ros2/actions/workflows/build.yml/badge.svg)](https://github.com/horus-arch/delsys_api_client_ros2/actions/workflows/build.yml)
[![Test](https://github.com/horus-arch/delsys_api_client_ros2/actions/workflows/test.yml/badge.svg)](https://github.com/horus-arch/delsys_api_client_ros2/actions/workflows/test.yml)
[![Lint](https://github.com/horus-arch/delsys_api_client_ros2/actions/workflows/lint.yml/badge.svg)](https://github.com/horus-arch/delsys_api_client_ros2/actions/workflows/lint.yml)
[![ROS 2 Jazzy](https://img.shields.io/badge/ROS_2-Jazzy-blue.svg)](https://docs.ros.org/en/jazzy/)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

ROS 2 node for the **Delsys Trigno wireless EMG sensors** on Linux, through the [Delsys API](https://delsys.com/product/delsys-api/): the base is connected to this computer, without Windows. It uses the library [delsys_api_client](https://github.com/horus-arch/delsys_api_client) and the messages of [human_msgs](https://github.com/horus-arch/human_msgs).

<p align="center">
  <img src="docs/images/trigno_centro.png" width="48%" alt="Trigno Centro with its charging station">
  <img src="docs/images/trigno_lite.png" width="48%" alt="Trigno Lite with its charging case">
</p>

## Features

- Raw EMG of all sensors of the base, in volts
- Acceleration, angular velocity, magnetic field and orientation
- Name of the muscle and of the body segment
- All sensors in one message, or a topic for each
- Messages as soon as the data arrives
- Gyroscope calibration
- Pairing
- Critical and optional sensors
- Rate and calibration on `/diagnostics`
- Optional reconnection after a loss
- Lifecycle node

The node does not offer everything that the library [delsys_api_client](https://github.com/horus-arch/delsys_api_client) can do, for example the foot switches, load cells and analog inputs, and the triggers of the base. That is out of the scope of this package, but [contributions](#contributing) are welcome. It was only tested with the **Trigno Centro** and the **Trigno Avanti**.

## Architecture

The node is a lifecycle node, and only wraps the library: that does the connection and all calculations. The library calls the node on its own thread, and the data is published there.

```mermaid
flowchart LR
    base(["Trigno base<br/>USB"])
    config["config/delsys_api.yaml"]
    services(["~/calibrate_imu<br/>~/pair"])

    subgraph node["delsys_api, a lifecycle node"]
        lifecycle["<b>DelsysApiNode</b><br/>steps of the lifecycle<br/>and the services"]
        client["<b>delsys_api_client</b><br/>bridge · units · time<br/>filter · calibration · report"]
        publisher["<b>DataPublisher</b><br/>values to messages"]
        diagnostics["<b>diagnostics</b><br/>report to words"]
        lifecycle --> client
        client -->|"EMG, inertial data"| publisher
        client -->|"report"| diagnostics
    end

    config -->|"parameters"| lifecycle
    services --> lifecycle
    base <-->|"library of Delsys"| client
    publisher --> data(["~/emg<br/>~/inertial<br/>~/emg_info"])
    diagnostics --> state(["/diagnostics"])
```

## The folder

| Folder | What goes in |
|---|---|
| `include/delsys_api_client_ros2/`, `src/` | the node |
| `parameters/` | [the declaration of all parameters](parameters/delsys_api_parameters.yaml) |
| `config/` | the parameter file to copy and change |
| `launch/` | the launch file, which is also the example |
| `test/` | the tests, without and with a base |
| `docs/` | the pictures |

## Requirements

- [ROS 2 Jazzy](https://docs.ros.org/en/jazzy/)
- [delsys_api_client](https://github.com/horus-arch/delsys_api_client#requirements), with the Delsys API, your key and your licence
- [human_msgs](https://github.com/horus-arch/human_msgs)

## Build

In the `src` folder of a workspace:

```bash
vcs import . < delsys_api_client_ros2/delsys_api_client_ros2.repos
```

In the workspace:

```bash
rosdep install --from-paths src --ignore-src -y
```

```bash
colcon build --packages-up-to delsys_api_client_ros2
```

After this first build, there are short commands in the folder of this package, with the workspace sourced: `make build`, `make test`, and `make` alone shows all of them.

## Usage

1. [Build the bridge](https://github.com/horus-arch/delsys_api_client#build), write the key and the licence into `~/delsys/key.txt` and `~/delsys/license.txt`, and [find the numbers of your sensors](https://github.com/horus-arch/delsys_api_client#usage). After `source install/setup.bash`:

```bash
delsys_api_monitor
```

2. Copy [the parameter file](config/delsys_api.yaml), and write your sensors into the copy:

```yaml
/**:
  ros__parameters:
    sensors: [right_thigh]
    right_thigh:
      number: 1
      mode: "EMG raw (1259 Hz), skin check (74 Hz), ACC 16g (148 Hz), GYRO 2000 dps (148 Hz), +/-11mv, 20-450Hz"
      muscles: [right_rectus_femoris]
      segment: right_upper_leg
```

The `mode` says what the sensor measures, and how fast. [The modes of the sensors](https://github.com/horus-arch/delsys_api_client/blob/main/docs/modes.md) helps to choose one: it has all modes of a Trigno Avanti in groups. Other sensors may have other modes, and `delsys_api_monitor` shows them. This node publishes only the raw EMG and the inertial data: a smoothed EMG (RMS) or the orientation of the sensor itself (OR) stays out.

3. Start the node:

```bash
ros2 launch delsys_api_client_ros2 delsys_api.launch.py config:=$HOME/my_sensors.yaml
```

4. Look at the data:

```bash
ros2 topic echo /sensors/delsys_api/emg
```

The launch file does the first two steps of the lifecycle by itself:

| Step | What the node does |
|---|---|
| `configure` | reads the parameters, starts the bridge, finds the base, gives each sensor its mode, and waits for its data |
| `activate` | turns the data on |
| `deactivate` | turns the data off; the connection stays |
| `cleanup` | disconnects, and ends the bridge |

When a step fails, the log says what to do. Then try it again, here for `configure`:

```bash
ros2 lifecycle set /sensors/delsys_api configure
```

The log also says when a warning begins and when it is over, for example that too little data arrives. `/diagnostics` shows how it is now.

### When something is lost

A sensor that is silent for a short time sends its data again by itself. But after some time without data its calibration is lost, because nobody knows how it has turned. After `lost_timeout` it is lost.

What happens then depends on `critical`:

| A sensor that is lost, or its calibration | What the node does |
|---|---|
| critical | goes through `on_error` to `unconfigured`, and stays there. `configure` and `activate` connect again |
| not critical | warns in the log and on `/diagnostics`; the rest goes on. When nothing is left, it goes to `unconfigured` too |

`critical` is `[all]`, `[none]`, or the names of some sensors.

With `critical: [none]` and `reconnect_attempts` the node connects to a lost base again by itself, and stays `active` meanwhile. An attempt is over quickly when there is no base: take 30 or more if its cable can be out for some time. Then call `~/calibrate_imu` again.

### Parameters

The most important ones. All of them are in [the parameter file](config/delsys_api.yaml), with their explanation: check it before the first start. The node reads them in the step `configure`.

| Parameter | Description |
|---|---|
| `api_folder` | the folder with the bridge |
| `key_file`, `license_file` | the names of the two files of Delsys. Never write the key or the licence itself into the parameters |
| `sensors` | a name for each sensor. Each one has its own block with the next four |
| `<name>.number` | the number that it was paired with |
| `<name>.mode` | what it measures, and how fast: a text that `delsys_api_monitor` shows. Empty: as it is in the sensor |
| `<name>.muscles` | the muscle of each EMG channel, as `right_rectus_femoris` |
| `<name>.segment` | the part of the body, as `right_upper_leg` |
| `publish_together` | one message with all sensors, or a topic for each sensor |
| `publish_inertial` | also what the inertial sensors measure. `false`: nothing needs a calibration |
| `critical` | what must work: `[all]`, `[none]`, or the names of some sensors |
| `lost_timeout` | after so many seconds without data a sensor is lost |
| `reconnect_attempts` | only with `critical: [none]`: so often the node connects to a lost base again by itself. Each attempt lasts up to `connect_timeout` |
| `time_source` | the time of the messages: `estimate`, made regular with the rate of the radio, or `arrival` |
| `diagnostics_period` | seconds between two messages on `/diagnostics`. A loss is looked for at the same time |
| `filter` | who calculates the orientation: `vqf`, `complementary` or `none` |

The names of the muscles and of the segments are those of [human_msgs](https://github.com/horus-arch/human_msgs), but any name works.

### Topics

| Topic | Description |
|---|---|
| `~/emg` | the raw EMG of all sensors, one message for each radio frame of 13.5 ms |
| `~/inertial` | what the inertial sensors of all sensors measure, and their orientation |
| `~/emg_info` | how the EMG is measured: device, range and filter. Sent once, also to a late listener |
| `/diagnostics` | how the base and each sensor work, each `diagnostics_period` while the data is on |

With `publish_together: false` the first two are `~/<name>/emg` and `~/<name>/inertial`. What the radio has lost is `NaN`. The axes and the units: see [delsys_api_client](https://github.com/horus-arch/delsys_api_client#axes-and-units). The node publishes no transforms.

### Services

| Service | When | Description |
|---|---|---|
| `~/calibrate_imu` | after `configure` | measures the offset of each gyroscope for 3 s, with **all sensors still**. The orientation begins again with heading 0. The answer comes at the end, and each call measures again |
| `~/pair` | before `configure` | pairs the first sensor of `sensors` that the base does not find. The log says when: then hold its button for 3 s; an Avanti has none: touch a magnet with it. The answer comes when it is paired, or after 30 s |

With each new calibration the topic with the orientation gets a new publisher, so that a listener can notice it.

```bash
ros2 service call /sensors/delsys_api/calibrate_imu std_srvs/srv/Trigger
```

To pair, start the launch file with `autostart:=false`.

> [!IMPORTANT]
> - **The key and the licence never go into git.** Only the names of their files are parameters.
> - **The time is that of the reception,** made regular with the rate of the radio. The delay of the radio and of the library of Delsys is not known, and is not in it.
> - **Nothing calibrates by itself,** unless you set `calibrate_imu_at_connect`. Until then the log and `/diagnostics` say "not calibrated". It is lost at `cleanup`.
> - **Only raw EMG and inertial data are published.** A mode without both is refused.

What to do with an error of the base or of a sensor: see [delsys_api_client](https://github.com/horus-arch/delsys_api_client#when-something-goes-wrong).

## Tests

The unit tests need no device: a small fake bridge simulates the behavior of a real base.

| Tests | Needs | What they check |
|---|---|---|
| Unit | nothing | parameters, messages, lifecycle, services and diagnostics |
| Feature | a base | lifecycle, topics and calibration |
| Performance | a base | rate, jitter, and the latency of each layer |

The unit tests:

```bash
make test
```

For the other two, lay the sensors flat and still on a table. They start the node themselves, with your parameters.

```bash
ros2 run delsys_api_client_ros2 feature_test --ros-args --params-file $HOME/my_sensors.yaml
```

```bash
ros2 run delsys_api_client_ros2 performance_test --seconds 60 --ros-args --params-file $HOME/my_sensors.yaml
```

The performance test prints its results, and saves them with all values in `performance_results/`. A failed limit is not always a fault of the software: the distance to the base or a busy computer can cause it too. The licence of Delsys does not let you publish them.

## Documentation

- **The sensors and their values:** [delsys_api_client](https://github.com/horus-arch/delsys_api_client), and the [page of Delsys](https://delsys.com/product/delsys-api/)
- **The messages:** [human_msgs](https://github.com/horus-arch/human_msgs)

## Contributing

- Install the tools once, and the checks at each commit once in your clone:

```bash
sudo apt install make clang-format clang-tidy cppcheck pre-commit
```

```bash
pre-commit install
```

- `make format` corrects the format. `make check` runs everything quick, and looks for a key or a licence: do it before a push.
- Only the unit tests run on GitHub. Before a pull request, run the feature and performance tests with a base.
- A new feature needs a test.

## License

MIT, see [LICENSE](LICENSE).
