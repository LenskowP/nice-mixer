import os
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def main():
    with tempfile.TemporaryDirectory(prefix="nice-mixer-pipewire-") as directory:
        config = Path(directory) / "wireplumber" / "wireplumber.conf.d"
        config.mkdir(parents=True)
        (config / "90-isolated.conf").write_text(
            "wireplumber.profiles = { main = { "
            "hardware.audio = disabled hardware.bluetooth = disabled "
            "hardware.video-capture = disabled } }\n"
        )
        env = os.environ.copy()
        env.update({
            "HOME": directory,
            "XDG_RUNTIME_DIR": directory,
            "PIPEWIRE_RUNTIME_DIR": directory,
            "XDG_CONFIG_HOME": directory,
            "XDG_STATE_HOME": directory,
            "PIPEWIRE_REMOTE": "pipewire-0",
            "QT_QPA_PLATFORM": "offscreen",
            "NICE_MIXER_ISOLATED_TEST": "1",
        })
        processes = []
        logs = []
        try:
            subprocess.run([sys.argv[1], "isolatedMissingServer"], env=env, check=True, timeout=15)
            for name in ("pipewire", "wireplumber"):
                log = open(Path(directory) / (name + ".log"), "w+")
                logs.append((name, log))
                processes.append(subprocess.Popen([name], env=env, stdout=log, stderr=subprocess.STDOUT))
                if name == "pipewire":
                    deadline = time.monotonic() + 10
                    while not (Path(directory) / "pipewire-0").exists():
                        if processes[-1].poll() is not None or time.monotonic() >= deadline:
                            raise RuntimeError("Private PipeWire server did not start")
                        time.sleep(0.05)

            subprocess.run(
                ["pw-cli", "create-node", "adapter",
                 '{ factory.name = support.null-audio-sink node.name = nice_mixer_integration_test_sink '
                 'media.class = Audio/Sink object.linger = true audio.position = [ FL FR ] }'],
                env=env, check=True, capture_output=True, text=True, timeout=10,
            )
            deadline = time.monotonic() + 10
            while True:
                status = subprocess.run(["wpctl", "status", "-n"], env=env,
                                        capture_output=True, text=True, timeout=5)
                if status.returncode == 0 and "nice_mixer_integration_test_sink" in status.stdout:
                    break
                if processes[1].poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("Test sink did not become available")
                time.sleep(0.1)

            playback = open(Path(directory) / "playback.log", "w+")
            logs.append(("playback", playback))
            silence = open("/dev/zero", "rb")
            processes.append(subprocess.Popen(
                ["pw-cat", "--playback", "--raw", "--rate", "48000", "--channels", "2",
                 "--format", "s16", "--target", "nice_mixer_integration_test_sink", "-"],
                env=env, stdin=silence, stdout=playback, stderr=subprocess.STDOUT))
            silence.close()
            deadline = time.monotonic() + 10
            while True:
                dump = subprocess.run(["pw-dump"], env=env, capture_output=True, text=True,
                                      check=True, timeout=5)
                nodes = [node for node in json.loads(dump.stdout)
                         if node.get("info", {}).get("props", {}).get("node.name")
                         == "nice_mixer_integration_test_sink"]
                if len(nodes) == 1 and nodes[0].get("info", {}).get("state") == "running":
                    break
                if processes[-1].poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("Silent playback did not activate the test sink")
                time.sleep(0.1)

            subprocess.run([sys.argv[1], "isolatedRoutingGraphSnapshot"],
                           env=env, check=True, timeout=20)
            subprocess.run([sys.argv[1], "isolatedPipeWireWrite"], env=env, check=True, timeout=40)
            subprocess.run([sys.argv[1], "isolatedVirtualSinkLifecycle"], env=env, check=True, timeout=30)
            subprocess.run([sys.argv[1], "isolatedTemporaryRouting"], env=env, check=True, timeout=45)
            subprocess.run([sys.argv[1], "isolatedReplacedOutput"], env=env, check=True, timeout=30)
            subprocess.run(
                ["pw-cli", "create-node", "adapter",
                 '{ factory.name = support.null-audio-sink node.name = nice_mixer_integration_test_sink '
                 'media.class = Audio/Sink object.linger = true audio.position = [ FL FR ] }'],
                env=env, check=True, capture_output=True, text=True, timeout=10,
            )
            deadline = time.monotonic() + 10
            while True:
                dump = subprocess.run(["pw-dump"], env=env, capture_output=True, text=True,
                                      check=True, timeout=5)
                nodes = [node for node in json.loads(dump.stdout)
                         if node.get("info", {}).get("props", {}).get("node.name")
                         == "nice_mixer_integration_test_sink"]
                if len(nodes) == 2:
                    break
                if time.monotonic() >= deadline:
                    raise RuntimeError("Duplicate test sink did not become available")
                time.sleep(0.1)
            subprocess.run([sys.argv[1], "isolatedDuplicateNodes"], env=env, check=True, timeout=20)
        except (RuntimeError, subprocess.SubprocessError) as error:
            print(f"Isolated PipeWire test failed: {error}", file=sys.stderr)
            for name, log in logs:
                log.flush()
                log.seek(0)
                print(f"--- {name} ---\n{log.read()}", file=sys.stderr)
            return 1
        finally:
            for process in reversed(processes):
                if process.poll() is None:
                    process.terminate()
                    try:
                        process.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait()
            for _, log in logs:
                log.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
