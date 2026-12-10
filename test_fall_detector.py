"""
Automated test harness for the Wearable Fall Detector.

Connects to the device over serial (here: the Wokwi simulator's virtual serial
port on localhost:4000), injects test inputs, and checks that the state machine
moves through the right states in the right order and within the right times.

Test commands understood by the firmware:
    f  -> inject a simulated fall (0.2 g free fall -> 3 g impact -> 1 g still)
    c  -> simulate a press of the cancel button

Run:  python3 test_fall_detector.py
"""

import time
import serial

PORT_URL = "rfc2217://localhost:4000"   # Wokwi for VS Code. For a real Uno use e.g. "/dev/cu.usbmodem1101"
BAUD = 115200

# Expected timings from the firmware (seconds)
ALARM_DELAY_MIN, ALARM_DELAY_MAX = 2.5, 5.0      # injection -> ALARM (impact + 1 s settle + 2 s still)
ALERT_DELAY_MIN, ALERT_DELAY_MAX = 9.0, 11.0     # ALARM -> ALERT_SENT (10 s cancel window)
CANCEL_MAX = 0.5                                 # button press -> CANCELLED


class Device:
    """Wraps the serial link and keeps a timestamped log of every line received."""

    def __init__(self, url, baud):
        self.ser = serial.serial_for_url(url, baudrate=baud, timeout=0.05)
        self.log = []

    def send(self, cmd):
        self.ser.write(cmd.encode())
        self.log.append((time.time(), ">> " + cmd))

    def read_line(self):
        raw = self.ser.readline()
        if not raw:
            return None
        line = raw.decode(errors="replace").strip()
        if line:
            self.log.append((time.time(), line))
        return line or None

    def wait_for(self, expected, timeout):
        """Wait until a line equal to `expected` arrives. Returns (time, lines_seen) or (None, lines_seen)."""
        seen = []
        end = time.time() + timeout
        while time.time() < end:
            line = self.read_line()
            if line is None:
                continue
            seen.append(line)
            if line == expected:
                return time.time(), seen
        return None, seen

    def quiet_period(self, seconds):
        """Collect everything received for `seconds`."""
        seen = []
        end = time.time() + seconds
        while time.time() < end:
            line = self.read_line()
            if line:
                seen.append(line)
        return seen

    def reset_to_monitoring(self):
        """Get the device back to MONITORING before each test (press cancel, let any test profile finish)."""
        self.send("c")
        self.quiet_period(1.0)
        self.ser.reset_input_buffer()


results = []


def check(name, condition, detail=""):
    results.append((name, bool(condition), detail))
    print(("PASS  " if condition else "FAIL  ") + name + ("  (" + detail + ")" if detail else ""))
    return condition


# ----------------------------------------------------------------- tests

def test_no_false_alarm_at_rest(dev):
    """With no input, the device must stay in MONITORING."""
    lines = dev.quiet_period(5.0)
    states = [l for l in lines if l.startswith("STATE,")]
    check("No false alarm at rest (5 s)", not states, "state changes: " + (", ".join(states) or "none"))


def test_full_fall_sequence(dev):
    """Fall with no cancel: FREEFALL -> IMPACT -> ALARM -> ALERT_SENT, with correct timing."""
    dev.send("f")
    t0 = time.time()

    t_free, _ = dev.wait_for("STATE,FREEFALL", 1.0)
    check("Fall: FREEFALL detected", t_free)

    t_imp, _ = dev.wait_for("STATE,IMPACT", 1.0)
    check("Fall: IMPACT detected", t_imp)

    t_alarm, _ = dev.wait_for("STATE,ALARM", 6.0)
    if check("Fall: ALARM raised", t_alarm):
        d = t_alarm - t0
        check("Fall: ALARM timing", ALARM_DELAY_MIN <= d <= ALARM_DELAY_MAX, "%.2f s after fall" % d)

    t_alert, _ = dev.wait_for("STATE,ALERT_SENT", 12.0)
    if check("Fall: ALERT_SENT after cancel window", t_alert) and t_alarm:
        d = t_alert - t_alarm
        check("Fall: cancel window length", ALERT_DELAY_MIN <= d <= ALERT_DELAY_MAX, "%.2f s" % d)

    dev.send("c")
    t_reset, _ = dev.wait_for("STATE,RESET", 1.0)
    check("Fall: button resets device after alert", t_reset)


def test_cancel_during_alarm(dev):
    """Pressing cancel during ALARM must cancel quickly and never send the alert."""
    dev.send("f")
    t_alarm, _ = dev.wait_for("STATE,ALARM", 6.0)
    if not check("Cancel: ALARM raised", t_alarm):
        return
    time.sleep(1.0)
    dev.send("c")
    t_press = time.time()
    t_cancel, _ = dev.wait_for("STATE,CANCELLED", 2.0)
    if check("Cancel: CANCELLED state", t_cancel):
        check("Cancel: response time", t_cancel - t_press <= CANCEL_MAX, "%.0f ms" % ((t_cancel - t_press) * 1000))
    later = dev.quiet_period(11.0)
    check("Cancel: no alert sent afterwards", "STATE,ALERT_SENT" not in later)


# ----------------------------------------------------------------- main

def main():
    print("Connecting to", PORT_URL, "...")
    dev = Device(PORT_URL, BAUD)
    print("Connected.\n")

    for test in (test_no_false_alarm_at_rest, test_full_fall_sequence, test_cancel_during_alarm):
        print("--- " + test.__name__)
        dev.reset_to_monitoring()
        test(dev)
        print()

    passed = sum(1 for _, ok, _ in results if ok)
    summary = "%d/%d checks passed" % (passed, len(results))
    print("=" * 40)
    print(summary)

    with open("test_report.txt", "w") as f:
        f.write("Wearable Fall Detector - test report\n")
        f.write(time.strftime("%Y-%m-%d %H:%M:%S") + "\n\n")
        for name, ok, detail in results:
            f.write(("PASS  " if ok else "FAIL  ") + name + ("  (" + detail + ")" if detail else "") + "\n")
        f.write("\n" + summary + "\n\nSerial log:\n")
        start = dev.log[0][0] if dev.log else 0
        for t, line in dev.log:
            f.write("%8.3f  %s\n" % (t - start, line))
    print("Report saved to test_report.txt")


if __name__ == "__main__":
    main()