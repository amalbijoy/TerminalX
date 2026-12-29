"""Uses Filesystem regressions to use mocks for deletion and making an isolated working tree."""

import contextlib
import errno
import io
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import call, patch

import TerminalX as tx

class FileCommands(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(self.temp.name)
        cwd = patch.object(tx, "CURRENT_DIR", os.getcwd())
        cwd.start()
        self.addCleanup(cwd.stop)

    def run_line(self, line):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertFalse(tx.execute_line(line))
        return output.getvalue()

    def test_rmdir_uses_only_the_empty_directory_operation(self):
        with patch("os.rmdir") as remove, patch("shutil.rmtree") as recursive:
            self.run_line("rd docs/samples")
            self.run_line('RMDIR "project/Source Files"')
            self.run_line("rd music/songs")
            self.assertEqual(remove.call_args_list, [
                call("docs/samples"), call("project/Source Files"), call("music/songs")
            ])
            recursive.assert_not_called()

    def test_rmdir_does_not_retry_recursively(self):
        with patch("os.rmdir", side_effect=OSError("not empty")) as remove, \
                patch("shutil.rmtree") as recursive:
            self.assertIn("not empty", self.run_line("rd folder"))
            remove.assert_called_once_with("folder")
            recursive.assert_not_called()

    def test_invalid_removal_never_modifies_anything(self):
        with patch("os.rmdir") as remove, patch("os.remove") as unlink, \
                patch("shutil.rmtree") as recursive:
            for line in ("rd /s folder", "rd folder /S", "rd /q", 'rd ""',
                         'rd "a" "b"', 'rm "bad', "del /s *.txt", "del /p foo", "del"):
                with self.subTest(line=line):
                    self.assertTrue(self.run_line(line))
            remove.assert_not_called()
            unlink.assert_not_called()
            recursive.assert_not_called()

    def test_glob_containing_a_directory_is_rejected_before_removal(self):
        Path("a.txt").touch()
        Path("b.txt").mkdir()
        with patch("os.remove") as remove:
            self.assertIn("directory", self.run_line("del *.txt"))
            remove.assert_not_called()
            self.run_line('del "*.txt"')
            remove.assert_called_once_with("*.txt")

    def test_copy_failure_before_publish_keeps_previous_bytes(self):
        Path("source").write_bytes(b"new bytes")
        Path("keep").write_bytes(b"old bytes")
        for operation in ("os.fsync", "shutil.copystat", "os.replace"):
            with self.subTest(operation=operation), patch(operation, side_effect=OSError("failed")):
                self.assertIn("failed", self.run_line("copy source keep"))
                self.assertEqual(Path("keep").read_bytes(), b"old bytes")
                self.assertEqual(set(os.listdir()), {"source", "keep"})

    def test_quotes_and_native_backslashes(self):
        with patch.object(tx, "_copy_file") as copy:
            self.run_line(r'cp "C:\My Files\test.txt" "D:\Backups\"')
            copy.assert_called_once_with(r"C:\My Files\test.txt", "D:\\Backups\\")
            self.run_line(r'cp "\\server\a b" "my #file"')
            copy.assert_called_with(r"\\server\a b", "my #file")

    def test_extra_arguments_never_truncate_destinations(self):
        for command, operation in (("copy", "TerminalX._copy_file"), ("mv", "os.rename"),
                                   ("rename", "os.rename")):
            with self.subTest(command=command), patch(operation) as op:
                self.assertIn("two arguments", self.run_line(command + " a b c"))
                self.run_line(command + ' "a b" "bad')
                op.assert_not_called()

    def test_quoted_path_workflow(self):
        self.run_line('mkdir "my notes"')
        self.run_line('cd /D "my notes"')
        self.assertEqual(Path(tx.CURRENT_DIR).name, "my notes")
        self.run_line('touch "my report.txt"')
        Path("my report.txt").write_text("one\ntwo\n", encoding="utf-8")
        self.run_line('cp "my report.txt" "report copy.txt"')
        self.assertIn("no differences", self.run_line('fc "my report.txt" "report copy.txt"'))
        self.run_line('ren "report copy.txt" "report v2.txt"')
        self.run_line('mv "report v2.txt" ".."')
        self.run_line("cd ..")
        self.assertIn("report v2.txt", self.run_line("ls"))
        self.assertEqual("one\ntwo\n", self.run_line('cat "report v2.txt"'))
        self.assertIn("report.txt", self.run_line('dir "my notes"'))

    def test_directory_self_move_and_dot_sources_preserve_contents(self):
        Path("docs/sub").mkdir(parents=True)
        marker = Path("docs/note")
        marker.write_bytes(b"keep")
        for line in ("move docs docs", "move docs ./docs", "move docs/. out",
                     "move docs/sub/.. out", "move docs/ docs/sub"):
            with self.subTest(line=line):
                self.assertIn("MOVE:", self.run_line(line))
                self.assertEqual(marker.read_bytes(), b"keep")
                self.assertFalse(Path("out").exists())
                self.assertFalse(Path("docs/sub/docs").exists())

    def test_directory_link_with_trailing_separator_cannot_empty_target(self):
        Path("docs").mkdir()
        Path("docs/note").write_bytes(b"keep")
        Path("dest").mkdir()
        try:
            Path("alias").symlink_to("docs", target_is_directory=True)
        except (OSError, NotImplementedError):
            self.skipTest("Directory symlinks are unavailable")
        for line in ("move alias/ out", "move alias/ dest", "move alias alias"):
            self.assertIn("MOVE:", self.run_line(line))
            self.assertTrue(Path("alias").is_symlink())
            self.assertEqual(Path("docs/note").read_bytes(), b"keep")
            self.assertFalse(Path("out").exists())
            self.assertFalse(Path("dest/alias").exists())

    def test_failed_file_rename_cannot_overwrite_the_destination(self):
        Path("source").write_bytes(b"new")
        Path("saved").write_bytes(b"old")
        for code in (errno.EACCES, errno.EIO):
            with patch("os.rename", side_effect=OSError(code, "failed")):
                self.assertIn("MOVE:", self.run_line("move source saved"))
            self.assertEqual(Path("source").read_bytes(), b"new")
            self.assertEqual(Path("saved").read_bytes(), b"old")

    def test_cross_device_move_rolls_back_failed_source_removal(self):
        Path("source").write_bytes(b"new")
        unlink = os.unlink

        def deny_source(path, *args, **kwargs):
            if path == "source":
                raise PermissionError("denied")
            return unlink(path, *args, **kwargs)

        with patch("os.rename", side_effect=OSError(errno.EXDEV, "cross-device")):
            with patch("os.unlink", side_effect=deny_source):
                self.assertIn("denied", self.run_line("move source saved"))
                self.assertFalse(Path("saved").exists())
                Path("saved").write_bytes(b"old")
                self.assertIn("denied", self.run_line("move source saved"))
                self.assertEqual(Path("saved").read_bytes(), b"old")
                self.assertEqual(Path("source").read_bytes(), b"new")
                self.assertEqual(set(os.listdir()), {"source", "saved"})
            self.assertIn("Move completed", self.run_line("move source saved"))
            self.assertEqual(set(os.listdir()), {"saved"})
            self.assertEqual(Path("saved").read_bytes(), b"new")

    def test_file_move_fallback_never_writes_through_link(self):
        Path("source").write_bytes(b"new")
        Path("target").write_bytes(b"old")
        try:
            Path("alias").symlink_to("target")
        except (NotImplementedError, OSError):
            self.skipTest("File symlinks are unavailable")
        with patch("os.rename", side_effect=OSError(errno.EXDEV, "cross-device")):
            self.assertIn("destination link", self.run_line("move source alias"))
        self.assertTrue(Path("alias").is_symlink())
        self.assertEqual(Path("source").read_bytes(), b"new")
        self.assertEqual(Path("target").read_bytes(), b"old")

    def test_directory_move_only_falls_back_between_filesystems(self):
        Path("docs").mkdir()
        Path("docs/note").write_bytes(b"keep")
        with patch("os.rename", side_effect=PermissionError(errno.EACCES, "denied")):
            self.assertIn("MOVE:", self.run_line("move docs out"))
        self.assertFalse(Path("out").exists())
        self.assertEqual(Path("docs/note").read_bytes(), b"keep")
        with patch("os.rename", side_effect=OSError(errno.EXDEV, "cross-device")):
            self.assertIn("Move completed", self.run_line("move docs/ out"))
        self.assertEqual(Path("out/note").read_bytes(), b"keep")
        self.assertFalse(Path("docs").exists())

    def test_rename_preserves_directory_and_existing_contents(self):
        Path("sub").mkdir()
        Path("sub/old").touch()
        self.run_line("ren sub/old new")
        self.assertTrue(Path("sub/new").exists())
        Path("sub/taken").write_text("keep", encoding="utf-8")
        self.assertIn("already exists", self.run_line("ren sub/new taken"))
        self.assertEqual("keep", Path("sub/taken").read_text(encoding="utf-8"))
        Path("sub/dir").mkdir()
        self.run_line(f'ren "sub/dir{os.sep}" moved')
        self.assertTrue(Path("sub/moved").is_dir())
        if os.name != "nt":
            self.assertIn("REN:", self.run_line('ren "sub/new/" bad'))
            self.assertTrue(Path("sub/new").exists())

    def test_del_reports_unsupported_switches_before_path_count(self):
        with patch("os.remove") as remove:
            self.assertIn("switches are unsupported", self.run_line('del "a b" /s'))
            remove.assert_not_called()

    def test_attrib_uses_current_dir_and_skips_broken_entries(self):
        Path("good").touch()
        try:
            Path("broken").symlink_to(Path("missing"))
        except (NotImplementedError, OSError):
            self.skipTest("Symlinks are unavailable")
        previous = os.getcwd()
        with tempfile.TemporaryDirectory() as other:
            try:
                os.chdir(other)
                output = self.run_line("attrib")
            finally:
                os.chdir(previous)
        self.assertIn("ATTRIB:", output)
        self.assertIn("good", output)

    def test_findstr_quoted_phrase_and_filename(self):
        Path("app log.txt").write_text("other\nHello World\n", encoding="utf-8")
        for name in ("FINDSTR", "grep", "find"):
            with self.subTest(name=name):
                output = self.run_line(f'{name} "hello world" "app log.txt"')
                self.assertEqual(output, "app log.txt:2:Hello World\n")
        self.assertIn("No matches", self.run_line('findstr otherword "app log.txt"'))

    def test_findstr_plain_and_malformed_inputs(self):
        Path("log").write_text("Problem\n", encoding="utf-8")
        self.assertIn("log:1:Problem", self.run_line("findstr problem log"))
        self.assertIn("log:1:Problem", self.run_line("findstr /I PROBLEM log"))
        with patch("builtins.open") as read:
            self.assertIn("quotation", self.run_line('findstr "Problem log'))
            self.run_line("findstr a b c")
            read.assert_not_called()

    def test_tail_head_sort_and_paging(self):
        Path("lines").write_text("\n".join(str(i) for i in range(21)), encoding="utf-8")
        self.assertEqual(self.run_line("head lines").splitlines(), list(map(str, range(10))))
        self.assertEqual(self.run_line("tail lines").splitlines(), list(map(str, range(11, 21))))
        with patch("sys.stdin.isatty", return_value=True), patch("builtins.input", return_value="") as pause:
            self.assertEqual(len(self.run_line("more lines").splitlines()), 21)
            pause.assert_called_once()
        Path("unsorted").write_text("z\na", encoding="utf-8")
        self.assertEqual("a\nz\n", self.run_line("sort unsorted"))

    def test_tree_does_not_descend_into_links(self):
        Path("folder").mkdir()
        Path("folder/example").touch()
        try:
            Path("folder/back").symlink_to(Path.cwd(), target_is_directory=True)
        except (NotImplementedError, OSError):
            self.skipTest("Directory symlinks are unavailable")
        output = self.run_line("tree")
        self.assertEqual(1, output.count("example"))
        self.assertEqual(1, output.count("back"))

if __name__ == "__main__":
    unittest.main()
