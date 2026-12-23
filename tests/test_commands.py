"""This exercises the command loop without contacting a network or signalling a process."""

import contextlib
import io
import os
import socket
import subprocess
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, call, patch

import TerminalX as tx

def capture(function, *args):
    output = io.StringIO()
    with contextlib.redirect_stdout(output):
        function(*args)
    return output.getvalue()

class PromptTests(unittest.TestCase):
    def test_every_command_and_alias_has_help(self):
        self.assertTrue(set(tx.ALIASES.values()) <= tx.COMMANDS.keys())
        for name in [*tx.COMMANDS, *tx.ALIASES]:
            with self.subTest(name=name):
                handler = tx.COMMANDS[tx.ALIASES.get(name, name)]
                self.assertIn(handler.usage, capture(tx.execute_line, f"HELP {name}"))
        self.assertNotIn("RD [/S]", capture(tx.cmd_help))

    def test_clear_dispatch_and_prompt(self):
        commands = ["cls", "CLEAR", "echo\thello", KeyboardInterrupt, EOFError]
        with patch("builtins.input", side_effect=commands) as read, \
                patch.object(tx, "COMMAND_HISTORY", []), \
                patch.object(tx, "_run_external_command") as external, \
                patch("os.system") as clear:
            console = io.StringIO()
            with contextlib.redirect_stdout(console), patch.object(console, "isatty", return_value=True):
                tx.main()
            output = console.getvalue()
        self.assertEqual(clear.call_count, 3)
        expected_dir = tx._prompt_directory(os.getcwd()) if sys.stdin.isatty() else os.getcwd()
        self.assertIn(expected_dir, read.call_args_list[0][0][0])
        self.assertNotIn("Error:", output)
        self.assertIn("hello", output)
        self.assertIn("Thank you", output)
        external.assert_not_called()

    def test_clear_never_writes_to_a_pipe(self):
        with patch("os.system") as clear:
            self.assertEqual(capture(tx.cmd_clear), "")
            clear.assert_not_called()

    def test_prompt_abbreviates_home_only_on_a_path_boundary(self):
        home = os.path.join(os.sep, "home", "example")
        with patch("os.path.expanduser", return_value=home):
            self.assertEqual(tx._prompt_directory(home), "~")
            self.assertEqual(tx._prompt_directory(os.path.join(home, "docs")), os.path.join("~", "docs"))
            self.assertEqual(tx._prompt_directory(home + "2"), home + "2")

    def test_disk_prompt_handles_cancel_and_end_of_input(self):
        for signal in (KeyboardInterrupt, EOFError):
            with patch("builtins.input", side_effect=signal):
                self.assertIn("Read-only", capture(tx.cmd_diskpart))

    def test_never_requires_hostname_resolution_at_startup(self):
        source = Path(tx.__file__).resolve()
        script = (
            "import socket, runpy, sys\n"
            "def offline(*args, **kwargs): raise OSError('offline')\n"
            "socket.gethostbyname = socket.getaddrinfo = offline\n"
            "runpy.run_path(sys.argv[1], run_name='__main__')"
        )
        result = subprocess.run(
            [sys.executable, "-S", "-c", script, str(source)],
            input="ver\ntaskkill\nexit\n", text=True, capture_output=True,
            check=True, timeout=15, env=dict(os.environ, PYTHONIOENCODING="ascii")
        )
        self.assertIn(f"Version {tx.__version__}", result.stdout)
        self.assertIn("Thank you", result.stdout)

    def test_read_only_disk_prompt_returns_to_terminal(self):
        usage = SimpleNamespace(total=123, free=42)
        with patch("builtins.input", side_effect=["list volume", "exit"]), \
                patch("shutil.disk_usage", return_value=usage):
            output = capture(tx.execute_line, "diskpart")
        self.assertIn("42 bytes free", output)
        self.assertNotIn("500 GB", output)

    def test_unsupported_tools_do_not_report_success(self):
        for line in ("cipher /w", "compact README.md"):
            self.assertIn("unsupported", capture(tx.execute_line, line))

    def test_timeout_forms(self):
        with patch("time.sleep") as sleep:
            for line in ("timeout /T 2", "timeout 0", "timeout /T 3 /NOBREAK", "timeout -1", "timeout /T"):
                capture(tx.execute_line, line)
            self.assertEqual(sleep.call_args_list, [call(2), call(0), call(3)])

    def test_color_and_title_validation(self):
        with patch.object(tx, "CURRENT_COLOR", ""), \
                patch.dict(tx.COLOR_CODES, {"default": "\033[0m"}):
            tx.cmd_color("0A")
            self.assertEqual(tx.CURRENT_COLOR, "\033[40;92m")
            for invalid in ("1", "33", "GG", "000"):
                self.assertIn("COLOR:", capture(tx.cmd_color, invalid))
            tx.cmd_color()
            self.assertEqual(tx.CURRENT_COLOR, tx.COLOR_CODES["default"])
        self.assertNotIn("\033", capture(tx.cmd_title, "a\033b"))

    def test_child_process_inherits_session_variables(self):
        with patch.dict(os.environ):
            tx.cmd_set("TX_TEST_VARIABLE=hello=world")
            child = subprocess.check_output(
                [sys.executable, "-c", "import os; print(os.environ['TX_TEST_VARIABLE'])"],
                text=True, timeout=10
            )
            self.assertEqual(child.strip(), "hello=world")
            tx.cmd_set("TX_TEST_VARIABLE=")
            self.assertNotIn("TX_TEST_VARIABLE", os.environ)
            tx.cmd_path(os.path.dirname(sys.executable))
            result = capture(tx.cmd_where, os.path.basename(sys.executable))
            self.assertTrue(os.path.samefile(result.strip(), sys.executable))

    def test_external_command_passes_literal_arguments_without_a_shell(self):
        line = 'another-tool "two words" "a | b"'
        with patch("subprocess.run") as run:
            tx.execute_line(line)
            expected = line if os.name == "nt" else ["another-tool", "two words", "a | b"]
            run.assert_called_once_with(expected, shell=False, check=False)

    def test_missing_executable_and_failed_process_report_errors(self):
        for error in [FileNotFoundError(), PermissionError("no access")]:
            with patch("subprocess.run", side_effect=error):
                self.assertIn("Command", capture(tx.execute_line, "missing-program"))

class PlatformTests(unittest.TestCase):
    def test_ping_count_and_position_on_windows_and_linux(self):
        for system, flag in [("Windows", "-n"), ("Linux", "-c")]:
            for args in ("-n 3 test-tool.example", "test-tool.example -n 3", "-c 3 test-tool.example"):
                with self.subTest(system=system, args=args), \
                        patch("platform.system", return_value=system), \
                        patch("subprocess.run") as run:
                    tx.cmd_ping(args)
                    run.assert_called_once_with(
                        ["ping", flag, "3", "test-tool.example"], shell=False, check=False
                    )

    def test_ping_rejects_invalid_or_ambiguous_arguments(self):
        with patch("subprocess.run") as run:
            for args in ["-n", "-n 0 host", "-c", "-c -1 host", "-t -n 1 host", "-bad", "one two", ""]:
                self.assertIn("PING:", capture(tx.cmd_ping, args))
            run.assert_not_called()

    def test_netstat_explicit_flags(self):
        with patch("subprocess.run") as run:
            tx.cmd_netstat("-a -n")
            run.assert_called_once_with(["netstat", "-a", "-n"], shell=False, check=False)

    def test_system_resolver_offline_and_online(self):
        record = (socket.AF_INET, socket.SOCK_STREAM, 0, "", ("192.0.2.1", 0))
        with patch("socket.getaddrinfo", return_value=[record, record]):
            output = capture(tx.cmd_nslookup, "example.org")
            self.assertEqual(output.count("192.0.2.1"), 1)
            self.assertNotIn("dns.google", output)
        with patch("socket.getaddrinfo", side_effect=socket.gaierror("offline")):
            self.assertIn("offline", capture(tx.cmd_nslookup, "example.org"))

    def test_interface_details_are_measured(self):
        addr = SimpleNamespace(family=socket.AF_INET, address="192.0.2.1", netmask="255.255.255.0")
        with patch.object(tx, "psutil") as stub:
            stub.net_if_addrs.return_value = {"test-adapter": [addr]}
            output = capture(tx.cmd_ipconfig, "/all")
            self.assertIn("test-adapter: 192.0.2.1", output)
            self.assertIn(addr.netmask, output)

    def test_restricted_process_information(self):
        with patch.object(tx, "psutil") as stub:
            stub.process_iter.return_value = [
                SimpleNamespace(info={"pid": 123, "name": None, "memory_info": None}),
                SimpleNamespace(info={"pid": 456}),
            ]
            self.assertIn("Unknown", capture(tx.cmd_tasklist))

    def test_no_process_module(self):
        with patch.object(tx, "psutil", None):
            self.assertIn("psutil", capture(tx.cmd_taskkill, "/pid 123"))
            self.assertIn("positive process ID", capture(tx.cmd_taskkill, "/pid 0"))
            self.assertIn("positive process ID", capture(tx.cmd_taskkill, "/pid -1"))
            self.assertIn("psutil", capture(tx.cmd_systeminfo))

    def test_unicode_digits_are_rejected_for_numeric_arguments(self):
        with patch("time.sleep") as sleep, patch("subprocess.run") as run, \
                patch.object(tx, "psutil") as stub:
            stub.Error = RuntimeError
            self.assertIn("TIMEOUT:", capture(tx.cmd_timeout, "\u0660"))
            self.assertIn("PING:", capture(tx.cmd_ping, "-c \u0661 127.0.0.1"))
            self.assertIn("TASKKILL:", capture(tx.cmd_taskkill, "/pid \u0662"))
            self.assertIn("TASKKILL:", capture(tx.cmd_taskkill, "\u0662"))
            sleep.assert_not_called()
            run.assert_not_called()
            stub.Process.assert_not_called()

    def test_whoami_and_systeminfo_handle_missing_passwd_entry(self):
        for exc in (KeyError("no user"), OSError("no user")):
            with patch("getpass.getuser", side_effect=exc), \
                    patch.dict(os.environ, {}, clear=False):
                os.environ.pop("USERDOMAIN", None)
                self.assertEqual(capture(tx.cmd_whoami), "Unknown\n")
                self.assertIn("Current user: Unknown", capture(tx.cmd_systeminfo))

    def test_taskkill_validation_and_dispatch_are_mocked(self):
        with patch.object(tx, "psutil") as stub:
            stub.Error = RuntimeError
            for args in ("", "/pid -1", "/pid 0", "/PID 10 /IM app", "/im", "/foo 1"):
                self.assertIn("TASKKILL", capture(tx.cmd_taskkill, args))
            stub.Process.assert_not_called()
            stub.process_iter.assert_not_called()
            capture(tx.execute_line, "kill 123")
            stub.Process.assert_called_once_with(123)
            stub.Process.return_value.terminate.assert_called_once_with()
            process = Mock(info={"name": "test app"}, pid=123)
            stub.process_iter.return_value = [process]
            capture(tx.cmd_taskkill, '/im "Test App" /f')
            process.kill.assert_called_once_with()
            process.terminate.assert_not_called()
            stub.Process.side_effect = stub.Error("access denied")
            self.assertIn("access denied", capture(tx.cmd_taskkill, "/PID 456"))

if __name__ == "__main__":
    unittest.main()
