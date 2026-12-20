#!/usr/bin/env python3
"""Integration tests using the compiled shell as a separate process."""
import os
from pathlib import Path
import select
import signal
import subprocess
import tempfile
import unittest

SHELL = Path(__file__).resolve().parents[1] / "minishell"


class ShellTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.cwd = Path(self.temp.name).resolve()

    def run_command(self, command):
        return subprocess.run(
            [str(SHELL), "-c", command],
            cwd=self.cwd, capture_output=True, text=True, timeout=5
        )

    def run_script(self, script, env=None):
        return subprocess.run(
            [str(SHELL)], input=script, cwd=self.cwd, env=env,
            capture_output=True, text=True, timeout=5
        )

    def assert_success(self, result, output):
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, output)

    def read_ready_line(self, process):
        ready, _, _ = select.select([process.stdout], [], [], 5)
        self.assertTrue(ready, "timed out waiting for child output")
        return process.stdout.readline()

    def test_external_command(self):
        self.assert_success(self.run_command("echo hello"), "hello\n")

    def test_quoting_and_escaping(self):
        command = r"""printf '<%s>\n' "two words" 'a|b' foo\ bar a"b"c '' "a\"b" 'c\d'"""
        self.assert_success(
            self.run_command(command),
            '<two words>\n<a|b>\n<foo bar>\n<abc>\n<>\n<a"b>\n<c\\d>\n'
        )

    def test_pipeline(self):
        result = self.run_command(r"printf 'alpha\nbeta\nbeta\n'|grep beta|wc -l")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), "2")

    def test_large_pipeline_does_not_deadlock(self):
        result = self.run_command("yes | head -n 20000 | wc -l")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), "20000")

    def test_pipeline_status_from_last_command(self):
        self.assertEqual(self.run_command("false | true").returncode, 0)
        self.assertEqual(self.run_command("true | false").returncode, 1)

    def test_output_append_and_input(self):
        result = self.run_script(
            'echo first > "my file.txt"\necho second >> "my file.txt"\n'
            'cat < "my file.txt" | grep second\n'
        )
        self.assert_success(result, "second\n")
        self.assertEqual((self.cwd / "my file.txt").read_text(), "first\nsecond\n")
        self.assert_success(self.run_command('echo new > "my file.txt"'), "")
        self.assertEqual((self.cwd / "my file.txt").read_text(), "new\n")

    def test_redirection_before_command_and_no_spaces(self):
        self.assert_success(self.run_command(">out echo hello"), "")
        self.assert_success(self.run_command("cat<out"), "hello\n")

    def test_redirections_are_applied_left_to_right(self):
        self.assert_success(self.run_command("echo contents > first > second"), "")
        self.assertEqual((self.cwd / "first").read_text(), "")
        self.assertEqual((self.cwd / "second").read_text(), "contents\n")

    def test_explicit_redirection_overrides_pipe(self):
        self.assert_success(self.run_command("echo hello > out | cat"), "")
        self.assertEqual((self.cwd / "out").read_text(), "hello\n")

    def test_missing_input_file(self):
        result = self.run_command("cat < missing.txt")
        self.assertEqual(result.returncode, 1)
        self.assertIn("missing.txt", result.stderr)

    def test_output_to_directory(self):
        result = self.run_command("echo hello > .")
        self.assertEqual(result.returncode, 1)
        self.assertTrue(result.stderr)

    def test_cd_persists_and_pwd(self):
        (self.cwd / "sub dir").mkdir()
        self.assert_success(
            self.run_script('cd "sub dir"\npwd\ncd ..\npwd\n'),
            f"{self.cwd / 'sub dir'}\n{self.cwd}\n"
        )

    def test_cd_home(self):
        new_home = self.cwd / "home"
        new_home.mkdir()
        self.assert_success(
            self.run_script("cd\npwd\n", env={**os.environ, "HOME": str(new_home)}),
            f"{new_home}\n"
        )

    def test_failed_cd_keeps_directory(self):
        result = self.run_script("cd missing\npwd\n")
        self.assert_success(result, f"{self.cwd}\n")
        self.assertIn("cd", result.stderr)

    def test_builtin_redirection_restores_stdout(self):
        result = self.run_script("pwd > saved\necho visible\npwd\n")
        self.assert_success(result, f"visible\n{self.cwd}\n")
        self.assertEqual((self.cwd / "saved").read_text(), f"{self.cwd}\n")

    def test_failed_builtin_redirection_restores_stdout(self):
        result = self.run_script("pwd > .\necho visible\n")
        self.assert_success(result, "visible\n")
        self.assertTrue(result.stderr)

    def test_pipeline_builtin_does_not_change_parent(self):
        (self.cwd / "sub").mkdir()
        self.assert_success(self.run_script("cd sub | cat\npwd\n"), f"{self.cwd}\n")
        self.assert_success(self.run_command("pwd | cat"), f"{self.cwd}\n")

    def test_exit(self):
        result = self.run_script("echo before\nexit 7\necho after\n")
        self.assertEqual(result.returncode, 7)
        self.assertEqual(result.stdout, "before\n")

    def test_exit_uses_previous_status(self):
        result = self.run_script("false\nexit\n")
        self.assertEqual(result.returncode, 1)

    def test_invalid_exit_does_not_terminate(self):
        result = self.run_script("exit nonsense\necho continued\n")
        self.assert_success(result, "continued\n")
        self.assertIn("exit", result.stderr)

    def test_pipeline_exit_does_not_terminate_parent(self):
        self.assert_success(self.run_script("exit 3 | cat\necho alive\n"), "alive\n")

    def test_missing_executable(self):
        result = self.run_command("nonexistent_minishell_test_command")
        self.assertEqual(result.returncode, 127)
        self.assertIn("nonexistent_minishell_test_command", result.stderr)

    def test_nonexecutable_file(self):
        file = self.cwd / "not-executable"
        file.write_text("echo never\n")
        file.chmod(0o644)
        result = self.run_command("./not-executable")
        self.assertEqual(result.returncode, 126)

    def test_failed_execution_does_not_kill_shell(self):
        result = self.run_script("nonexistent_minishell_test_command\necho recovered\n")
        self.assert_success(result, "recovered\n")
        self.assertTrue(result.stderr)

    def test_malformed_input(self):
        for command in ["| echo", "echo |", "echo || cat", "echo >",
                        "cat < | wc", "echo 'unclosed", 'echo "unclosed',
                        "echo trailing\\", "echo &", "echo a; echo b", "> out"]:
            with self.subTest(command=command):
                result = self.run_command(command)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn("syntax error", result.stderr)
                self.assertEqual(result.stdout, "")

    def test_recovery_after_parse_error(self):
        result = self.run_script("echo |\necho recovered\n")
        self.assert_success(result, "recovered\n")
        self.assertIn("syntax error", result.stderr)

    def test_empty_input(self):
        self.assert_success(self.run_script("\n   \n\t\n"), "")

    def test_all_direct_children_reaped(self):
        process = subprocess.Popen(
            [str(SHELL)], cwd=self.cwd, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
        )
        try:
            process.stdin.write("true | true | true\n" * 25 + "help\n")
            process.stdin.flush()
            self.assertIn("Built-ins:", self.read_ready_line(process))
            snapshot = subprocess.run(
                ["ps", "-e", "-o", "pid=", "-o", "ppid=", "-o", "stat="],
                capture_output=True, text=True, timeout=5, check=True
            )
            children = []
            for line in snapshot.stdout.splitlines():
                fields = line.split(maxsplit=2)
                if len(fields) == 3 and int(fields[1]) == process.pid:
                    children.append(fields)
            self.assertEqual(children, [], f"Unreaped direct children: {children}")
            process.stdin.write("exit\n")
            process.stdin.flush()
            process.communicate(timeout=5)
            self.assertEqual(process.returncode, 0)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate(timeout=5)

    def test_interrupt_terminates_foreground_child_but_not_shell(self):
        process = subprocess.Popen(
            [str(SHELL)], cwd=self.cwd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True, start_new_session=True
        )
        try:
            process.stdin.write("sh -c 'echo ready; exec sleep 30'\n")
            process.stdin.flush()
            self.assertEqual(self.read_ready_line(process), "ready\n")
            os.killpg(process.pid, signal.SIGINT)
            output, errors = process.communicate("echo survived\nexit\n", timeout=5)
            self.assertEqual(output, "survived\n", errors)
            self.assertEqual(process.returncode, 0)
        finally:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGKILL)
                process.communicate(timeout=5)


if __name__ == "__main__":
    unittest.main(verbosity=2)
