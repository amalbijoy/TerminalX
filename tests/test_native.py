"""Run both standalone prompts on the same inputs in isolated working trees."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

import TerminalX as tx

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"


class NativeParity(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.build.cleanup)
        cls.binary = Path(cls.build.name).resolve() / ("terminalx-c.exe" if WINDOWS else "terminalx-c")
        cc = os.environ.get("CC", "gcc" if WINDOWS else "cc")
        if not shutil.which(cc):
            if os.environ.get("CI"):
                raise RuntimeError("Native tests require a C11 compiler")
            raise unittest.SkipTest("No C11 compiler available")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-Wswitch"]
        libs = ["-lws2_32", "-liphlpapi", "-lpsapi"] if WINDOWS else []
        subprocess.run([cc, *flags, str(ROOT / "TerminalX.c"), "-o", str(cls.binary), *libs],
                       check=True, timeout=90)
        if WINDOWS:
            # Use real executables for CreateProcess without contacting a live host.
            stub = cls.binary.with_name("fixture.c")
            stub.write_text('#include <stdio.h>\nint main(int n, char **args) {\n'
                            '    for (int i=1; i<n; i++) printf("arg <%s>\\n", args[i]);\n'
                            '    return 0;\n}\n', encoding="ascii")
            subprocess.run([cc, *flags, str(stub), "-o", str(stub.with_suffix(".exe"))],
                           check=True, timeout=30)
        cls.editions = [[sys.executable, str(ROOT / "TerminalX.py")], [str(cls.binary)]]

    def run_both(self, lines, files=None, directories=(), eof=False, strict=True, setup=None):
        results = []
        for command in self.editions:
            with tempfile.TemporaryDirectory(prefix="tx suite ") as tmp:
                root = Path(tmp).resolve()
                for name in directories:
                    (root / name).mkdir(parents=True)
                for name, data in (files or {}).items():
                    (root / name).write_bytes(data)
                if setup:
                    setup(root)
                env = dict(os.environ, HOME=str(root), USERPROFILE=str(root),
                           NO_COLOR="1", PYTHONIOENCODING="utf-8", PYTHONUTF8="1")
                env.pop("ECHO", None)
                script = "\n".join(lines) + "\n" + ("" if eof else "exit\n")
                run = subprocess.run(command, input=script.encode(), capture_output=True,
                                     check=True, cwd=root, timeout=20, env=env)
                output = run.stdout.decode("utf-8").replace("\r\n", "\n")
                self.assertIn("Type HELP for commands.", output)
                self.assertEqual(output.count("Thank you for using TerminalX!"), 1)
                output = output.split("Type HELP for commands.\n", 1)[1]
                output = output.replace(str(root), "<tmp>")
                state = {p.relative_to(root).as_posix(): None if p.is_dir() else p.read_bytes()
                         for p in root.rglob("*") if not p.is_symlink()}
                results.append((output, state))
        self.assertEqual(results[0][1], results[1][1])
        if strict:
            self.assertEqual(results[0][0], results[1][0])
        return results

    @unittest.skipIf(WINDOWS, "requires POSIX file size limits")
    def test_failed_copy_preserves_destination_and_removes_partial_files(self):
        import resource
        import signal

        def limit_writes():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (1024, 1024))

        for command in self.editions:
            with self.subTest(command=command), tempfile.TemporaryDirectory() as folder:
                root = Path(folder)
                before = {"large": b"x" * 16384, "keep": b"original"}
                for name, data in before.items():
                    (root / name).write_bytes(data)
                run = subprocess.run(command, cwd=root, preexec_fn=limit_writes,
                                     input=b"copy large keep\ncp large new\nexit\n",
                                     capture_output=True, check=True, timeout=15)
                self.assertEqual(run.stdout.count(b"COPY:"), 2)
                self.assertNotIn(b"1 file copied.", run.stdout)
                self.assertEqual({p.name: p.read_bytes() for p in root.iterdir()}, before)

    def test_successful_replacement_and_same_file_guard(self):
        data = b"new\x00bytes" * 10000
        for output, state in self.run_both(
                ["cp src dest", "copy src folder", "cp src ./src"],
                {"src": data, "dest": b"longer old text", "folder/src": b"old"},
                ["folder"], strict=False):
            self.assertEqual(output.count("1 file copied."), 2)
            self.assertIn("COPY:", output)
            self.assertEqual(state, {"src": data, "dest": data, "folder": None, "folder/src": data})

    def test_copy_through_existing_destination_link(self):
        def link(root):
            try:
                (root / "alias").symlink_to("target")
            except (OSError, NotImplementedError):
                self.skipTest("Cannot create links")
        for output, state in self.run_both(["copy src alias"], {"src": b"ok", "target": b"old"},
                                           setup=link):
            self.assertIn("1 file copied.", output)
            self.assertEqual(state, {"src": b"ok", "target": b"ok"})

    def test_move_preserves_dangling_links_and_sources(self):
        for command in self.editions:
            with self.subTest(command=command), tempfile.TemporaryDirectory() as folder:
                root = Path(folder)
                (root / "dir").mkdir()
                (root / "note").write_bytes(b"keep")
                (root / "docs").mkdir()
                (root / "docs" / "item").touch()
                links = [root / "dir" / "note", root / "dir" / "docs", root / "alias"]
                try:
                    for link in links:
                        link.symlink_to("missing")
                except (OSError, NotImplementedError):
                    self.skipTest("Cannot create links")
                targets = [os.readlink(link) for link in links]
                run = subprocess.run(command, cwd=root, capture_output=True, check=True,
                                     input=b"move note dir\nmv docs/ dir\nmv note alias\nexit\n",
                                     timeout=15)
                self.assertEqual(run.stdout.count(b"MOVE:"), 3)
                self.assertNotIn(b"Move completed.", run.stdout)
                self.assertEqual((root / "note").read_bytes(), b"keep")
                self.assertTrue((root / "docs" / "item").is_file())
                self.assertEqual([os.readlink(link) for link in links], targets)

    def test_help_catalog_including_every_alias(self):
        names = list(tx.COMMANDS) + list(tx.ALIASES)
        results = self.run_both(["help", "help no-such-builtin"] + ["help " + n for n in names])
        for text, _ in results:
            for name in names:
                self.assertIn(tx.COMMANDS[tx.ALIASES.get(name, name)].usage, text)

    def test_quoted_path_workflow_and_nested_directories(self):
        commands = ['md "my notes/sub"', 'mkdir "my notes/sub"', 'cd /D "my notes"', "pwd",
                    'touch "my report.txt"', 'cp "my report.txt" "report copy.txt"',
                    'fc "my report.txt" "report copy.txt"', 'ren "report copy.txt" "report v2.txt"',
                    'mv "report v2.txt" ".."', "cd ..", 'rm "report v2.txt"', 'rd "my notes/sub"',
                    "cd ~", "cd"]
        out, state = self.run_both(commands)[0]
        self.assertEqual(state, {"my notes": None, "my notes/my report.txt": b""})
        self.assertIn("no differences", out)
        self.assertIn("1 file(s) deleted", out)

    def test_files_and_aliases(self):
        data = b"z\r\nHello World!\r\nalpha\n"
        cmds = ['cat "log file"', 'type "log file"   ', 'grep "hello world" "log file"',
                'find /I alpha "log file"', 'findstr missing "log file"', 'sort "log file"',
                'copy "log file" "same file"', 'rename "same file" copy',
                'fc "log file" copy', 'fc "log file" other', 'move copy docs',
                'delete "log file"', 'rm other', 'mkdir temp', 'rmdir temp']
        out, state = self.run_both(cmds, {"log file": data, "other": b"z\n"}, ["docs"])[0]
        self.assertEqual(state, {"docs": None, "docs/copy": data})
        self.assertIn("log file:2:Hello World!", out)
        self.assertIn("[end of file]", out)

    @unittest.skipUnless(os.path.isdir("/dev/shm") and os.access("/dev/shm", os.W_OK),
                         "requires a second writable filesystem")
    def test_cross_device_move_preserves_destination_link_and_both_files(self):
        for command in self.editions:
            with tempfile.TemporaryDirectory() as src, tempfile.TemporaryDirectory(dir="/dev/shm") as dst:
                if os.stat(src).st_dev == os.stat(dst).st_dev:
                    self.skipTest("Both temporary directories are on the same filesystem")
                source, target, link = Path(src, "source"), Path(dst, "target"), Path(dst, "link")
                source.write_bytes(b"new")
                target.write_bytes(b"old")
                link.symlink_to("target")
                run = subprocess.run(command, input=f'move source "{link}"\nexit\n', text=True,
                                     capture_output=True, cwd=src, timeout=20, check=True)
                self.assertIn("destination link", run.stdout)
                self.assertNotIn("Move completed", run.stdout)
                self.assertEqual(os.readlink(link), "target")
                self.assertEqual(target.read_bytes(), b"old")
                self.assertEqual(source.read_bytes(), b"new")

    def test_more_does_not_consume_piped_commands(self):
        for out, _ in self.run_both(["more data", "echo first", "echo second"], {"data": b"line\n" * 41}):
            self.assertNotIn("-- More --", out)
            self.assertEqual(out.count("line\n"), 41)
            self.assertIn("first", out)
            self.assertIn("second", out)

    def test_text_paging_tail_ring_and_nul_bytes(self):
        for n in (0, 10, 11, 21, 40):
            with self.subTest(lines=n):
                text = "\n".join("line " + str(i) for i in range(n))
                lines = ["head data", "tail data", "more data"]
                self.run_both(lines + ["type other"], {"data": text.encode(), "other": b"a\x00b\n"})

    def test_long_input_echo_state_and_noninteractive_display(self):
        text = "\u03bb" * 12000
        lines = ["  EcHo\thello", "echo off", "echo", "echo " + text, "echo on", "echo",
                 "title Sample", "color 0A", "color 33", "color", "cls", "clear", "echo done"]
        output, _ = self.run_both(lines)[0]
        self.assertIn(text, output)
        self.assertNotIn("\033", output)
        self.assertNotIn("\x0c", output)
        self.assertIn("ECHO is OFF.", output)
        self.assertIn("done", output)

    def test_end_of_input_and_exit_validation(self):
        for name in ("quit", "EXIT", "logout"):
            out, _ = self.run_both([name+" argument", "echo before", name, "echo after"])[0]
            self.assertIn("before", out)
            self.assertNotIn("after", out)
        self.run_both(["", "echo eof"], eof=True)

    def test_invalid_operations_preserve_data(self):
        original = {"safe.txt": b"original", "other.txt": b"keep", "folder/info": b"child"}
        lines = ["copy safe.txt safe.txt", "cp safe.txt other.txt extra", 'mv "safe.txt" "bad',
                 "ren safe.txt other.txt", "rd /s folder", "rd folder", "del /q safe.txt",
                 'del "safe.txt" "other.txt"', "del *.txt", 'rm "bad', 'mkdir ""', 'rd ""',
                 "type folder", "echo still running"]
        for output, state in self.run_both(lines, original, ["folder", "dir.txt"], strict=False):
            self.assertEqual(state, dict(original, folder=None, **{"dir.txt": None}))
            for label in ("COPY:", "REN:", "MOVE:", "RD:", "DEL:", "MD:", "TYPE:"):
                self.assertIn(label, output)
            self.assertIn("still running", output)

    def test_touch_respects_trailing_directory_separators(self):
        invalid = ["touch draft/", 'touch "new file//"', "touch existing/"]
        if WINDOWS:
            invalid.append('touch "other\\"')
        commands = invalid + ["touch ordinary", "touch existing"]
        for output, files in self.run_both(commands, {"existing": b"keep"}, strict=False):
            self.assertEqual(files, {"existing": b"keep", "ordinary": b""})
            self.assertEqual(output.count("TOUCH:"), len(invalid))

    def test_touch_preserves_files_when_dot_requires_a_directory(self):
        for command in self.editions:
            with self.subTest(command=command), tempfile.TemporaryDirectory() as folder:
                existing = Path(folder) / "existing"
                existing.write_bytes(b"keep")
                os.utime(existing, (1280000000, 1280000000))
                before = existing.stat().st_mtime_ns
                run = subprocess.run(command, cwd=folder, capture_output=True, check=True,
                                     input=b"touch draft/.\ntouch existing/.\ntouch ./ok\nexit\n",
                                     timeout=15)
                self.assertEqual(run.stdout.count(b"TOUCH:"), 2)
                self.assertEqual(existing.stat().st_mtime_ns, before)
                self.assertFalse((Path(folder) / "draft").exists())
                self.assertTrue((Path(folder) / "ok").is_file())

    def test_move_refuses_another_name_for_the_same_file(self):
        def hard_link(root):
            try:
                os.link(root / "source", root / "alias")
            except (OSError, NotImplementedError):
                self.skipTest("Cannot create hard links")

        for out, state in self.run_both(["move source alias", "mv source ./source"],
                                        {"source": b"data"}, setup=hard_link):
            self.assertEqual(out.count("MOVE: Source and destination are the same file."), 2)
            self.assertNotIn("Move completed.", out)
            self.assertEqual(state, {"source": b"data", "alias": b"data"})

    def test_trailing_separator_requires_a_directory_source(self):
        commands = ['copy "note file/" dest', 'move "note file//" dest',
                    'cp "note file/" other', 'mv "note file/" other']
        if WINDOWS:
            commands.extend(['copy "note file\\\\" dest', 'move "note file\\" dest'])
        for out, state in self.run_both(commands, {"note file": b"original"}, ["dest"]):
            self.assertEqual(state, {"note file": b"original", "dest": None})
            self.assertEqual(out.count("Source is not a directory."), len(commands))

        for _, state in self.run_both(["move docs/ dest"], {"docs/note": b"text"}, ["docs", "dest"]):
            self.assertEqual(state, {"dest": None, "dest/docs": None, "dest/docs/note": b"text"})

    def test_wildcards_and_quoted_literal(self):
        data = {"a.tmp": b"a", "b.tmp": b"b", "keep": b"k", ".hidden.tmp": b"hidden"}
        for out, state in self.run_both(['del "*.tmp"', "del ?.tmp"], data, strict=False):
            self.assertEqual(state, {"keep": b"k", ".hidden.tmp": b"hidden"})
            self.assertIn("2 file(s) deleted.", out)

    def test_directory_and_tree(self):
        lines = ["tree folder", 'dir "folder"', "ls folder", "attrib folder", "attrib folder/a"]
        for out, _ in self.run_both(lines, {"folder/a": b"z"*1234}, ["folder/sub"], strict=False):
            self.assertIn("1,234 bytes", out)
            self.assertIn("1 File(s)", out)
            self.assertIn("1 Dir(s)", out)
            self.assertIn("|-- sub", out)
            self.assertIn("D          folder", out)

    def test_move_keeps_a_directory_link_with_a_trailing_separator_in_place(self):
        for command in self.editions:
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                (root / "docs").mkdir()
                (root / "out").mkdir()
                try:
                    (root / "alias").symlink_to("docs", target_is_directory=True)
                except (NotImplementedError, OSError):
                    self.skipTest("Cannot create directory links")
                run = subprocess.run(command, input=b"move alias/ out\nmv alias// renamed\nexit\n",
                                     capture_output=True, check=True, cwd=root, timeout=20)
                self.assertEqual(run.stdout.count(b"Remove the trailing separator"), 2)
                self.assertTrue((root / "alias").is_symlink())
                self.assertTrue((root / "alias").samefile(root / "docs"))
                self.assertFalse(os.path.lexists(root / "out/alias"))
                self.assertFalse(os.path.lexists(root / "renamed"))

    def test_tree_treats_a_link_at_the_root_as_a_leaf(self):
        def setup(root):
            try:
                (root / "alias").symlink_to("docs", target_is_directory=True)
            except (NotImplementedError, OSError):
                self.skipTest("Cannot create directory links")

        lines = ["tree alias", "tree alias/", "tree alias//./."]
        for out, _ in self.run_both(lines, {"docs/marker": b"keep"}, ["docs"], setup=setup):
            self.assertEqual(out.count("alias"), 3)
            self.assertNotIn("marker", out)

    def test_attrib_hidden_directory_with_trailing_separators(self):
        lines = ["attrib .hidden", "attrib .hidden/", "attrib .hidden//"]
        for out, _ in self.run_both(lines, directories=[".hidden"]):
            self.assertEqual(out.count("DH         .hidden"), 3)

    def test_attrib_uses_the_directory_name_before_current_directory_suffixes(self):
        lines = ["attrib visible/.", "attrib visible//././", "attrib .hidden/."]
        for out, _ in self.run_both(lines, directories=["visible", ".hidden"]):
            self.assertEqual(out.count("D          visible"), 2)
            self.assertIn("DH         .hidden", out)

    def test_no_traversal_through_symlinks(self):
        def link(root):
            try:
                (root / "docs/back").symlink_to(root, target_is_directory=True)
                os.link(root / "file", root / "alias")
            except (NotImplementedError, OSError):
                self.skipTest("Cannot create links")
        for output, state in self.run_both(["tree docs", "cp file alias"], {"file": b"keep"},
                                           ["docs"], setup=link, strict=False):
            self.assertEqual(output.count("back"), 1)
            self.assertEqual(state["file"], b"keep")

    def test_external_argv_and_session_environment(self):
        helper = (b"import os,sys\n"
                  b"print(os.environ['TX_VALUE'], repr(sys.argv[1:]))\n")
        exe = Path(sys.executable).resolve()
        commands = ["set TX_VALUE=hello=world", "set TX_VALUE", "path "+str(exe.parent),
                    "path", 'where "' + exe.name + '"', "which tx-missing-123",
                    '"' + str(exe) + '" helper.py "two words" "a | b" "v > injected"',
                    "set TX_VALUE=", "set TX_VALUE"]
        for output, state in self.run_both(commands, {"helper.py": helper}, strict=False):
            self.assertIn("hello=world ['two words', 'a | b', 'v > injected']", output)
            self.assertIn("Environment variable TX_VALUE not defined.", output)
            self.assertIn("Could not find executable: tx-missing-123", output)
            self.assertNotIn("Could not find executable: " + exe.name, output)
            self.assertNotIn("injected", state)

    def test_read_only_disk_prompt_and_unsupported_commands(self):
        self.run_both(["diskpart", "help", "exit", "compact data", "cipher /w", "timeout /T 0 /NOBREAK"])
        for output, _ in self.run_both(["diskpart", "list volume", "exit"], strict=False):
            self.assertRegex(output, r"[\d,]+ bytes total, [\d,]+ bytes free")

    def test_platform_values(self):
        for output, _ in self.run_both(["ver", "version", "systeminfo", "date", "time",
                                        "hostname", "whoami", "ps"], strict=False):
            self.assertEqual(output.count("Version " + tx.__version__), 2)
            for label in ("Based on:", "Architecture:", "Current user:", "Host name:",
                          "Operating system:", "The current date is:", "The current time is:",
                          "Image Name", "PID", "Memory Usage"):
                self.assertIn(label, output)

    def test_network_and_process_argument_validation(self):
        self.run_both(["ping -n", "ping -c 0 localhost", "ping -t -c 1 localhost",
                       "ping --invalid", "ipconfig /bad", "taskkill /?", "kill /bad",
                       "taskkill /pid 0", "taskkill /pid -1", "kill /pid 3 /im test"])

    def test_numeric_lookup_and_local_interface_masks(self):
        self.run_both(["nslookup 127.0.0.1", "nslookup", "127.0.0.1"])
        for out, _ in self.run_both(["ipconfig", "ipconfig /all"], strict=False):
            self.assertEqual(out.count("Host name:"), 2)
            if not os.environ.get("CI") and ("IPCONFIG:" in out or tx.psutil is None):
                continue
            self.assertRegex(out, r"  mask [\da-fA-F:.]+")

    def test_host_utilities_receive_separate_arguments(self):
        # Stub both tools. Do not send packets or inspect live connections.
        def fixtures(root):
            for name in ("ping", "netstat"):
                if WINDOWS:
                    shutil.copyfile(self.binary.with_name("fixture.exe"), root / (name + ".exe"))
                    continue
                path = root / name
                path.write_text('#!/bin/sh\nprintf "arg <%s>\\n" "$@"\n', encoding="utf-8")
                path.chmod(0o700)
        for output, _ in self.run_both(["path .", "ping example.test -c 2",
                                       'netstat "-x y" -n'], setup=fixtures):
            self.assertIn("arg <2>\narg <example.test>", output)
            self.assertIn("arg <-x y>\narg <-n>", output)

    def test_edge_cases_and_validation_parity(self):
        commands = [
            'ren "sub/old/" new',
            'del "a b" /s',
            "title a\u009bb",
            "timeout \u0660",
            "ping -c \u0661 127.0.0.1",
            "taskkill /pid \u0662",
        ]
        out, state = self.run_both(commands, directories=["sub/old"])[0]
        self.assertEqual(state, {"sub": None, "sub/new": None})
        self.assertIn("Deletion switches are unsupported.", out)
        self.assertIn("TITLE: Use a printable title.", out)
        self.assertIn("TIMEOUT:", out)
        self.assertIn("PING:", out)
        self.assertIn("TASKKILL:", out)

    def test_attrib_continues_after_broken_symlink(self):
        def broken(root):
            try:
                (root / "broken").symlink_to(root / "missing")
            except (NotImplementedError, OSError):
                self.skipTest("Symlinks are unavailable")
        for out, _ in self.run_both(["attrib"], {"good": b"ok"}, setup=broken, strict=False):
            if WINDOWS:
                self.assertTrue("ATTRIB:" in out or "broken" in out, out)
            else:
                self.assertIn("ATTRIB:", out)
            self.assertIn("good", out)


if __name__ == "__main__":
    unittest.main()
