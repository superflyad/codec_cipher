"""Check that a failed CLI password read restores terminal echo on POSIX."""

import os
import pty
import select
import subprocess
import sys
import tempfile
import termios
import time
from pathlib import Path


def wait_for_prompt(master: int, prompt: bytes, process: subprocess.Popen[bytes]) -> None:
    output = bytearray()
    deadline = time.monotonic() + 10
    while prompt not in output:
        if time.monotonic() >= deadline or process.poll() is not None:
            raise AssertionError(f"CLI did not request {prompt!r}: {bytes(output)!r}")
        readable, _, _ = select.select([master], [], [], 0.1)
        if readable:
            output.extend(os.read(master, 4096))


def wait_for_echo(slave: int, enabled: bool) -> None:
    deadline = time.monotonic() + 5
    while bool(termios.tcgetattr(slave)[3] & termios.ECHO) != enabled:
        if time.monotonic() >= deadline:
            raise AssertionError(f"Terminal echo did not become {enabled}")
        time.sleep(0.01)


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit("usage: test_cli_password_tty.py <codec_cipher executable>")
    executable = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / "source.bin"
        output = Path(directory) / "encrypted.ccf"
        source.write_bytes(b"terminal restore test")
        master, slave = pty.openpty()
        process = None
        try:
            initial = termios.tcgetattr(slave)
            initial[3] |= termios.ECHO
            termios.tcsetattr(slave, termios.TCSANOW, initial)
            process = subprocess.Popen(
                [executable, "encrypt", str(source), str(output)],
                stdin=slave, stdout=slave, stderr=slave, close_fds=True,
            )
            wait_for_prompt(master, b"Password: ", process)
            wait_for_echo(slave, False)
            os.write(master, b"example password\n")
            wait_for_prompt(master, b"Confirm password: ", process)
            wait_for_echo(slave, False)
            os.write(master, b"\x04")  # EOF at an empty canonical-mode line.
            if process.wait(timeout=10) == 0:
                raise AssertionError("CLI accepted an unreadable confirmation")
            if not termios.tcgetattr(slave)[3] & termios.ECHO:
                raise AssertionError("CLI left terminal echo disabled after read failure")
            if output.exists():
                raise AssertionError("CLI wrote an output after read failure")
        finally:
            if process is not None and process.poll() is None:
                process.kill()
                process.wait()
            os.close(master)
            os.close(slave)
    print("CLI terminal echo restored after password read failure")


if __name__ == "__main__":
    main()
