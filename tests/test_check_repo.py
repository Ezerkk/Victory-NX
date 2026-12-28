# SPDX-License-Identifier: GPL-2.0-or-later
import os, shutil, subprocess, sys, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import check_repo  # noqa: E402


class Problem(unittest.TestCase):
    def test_blocked_by_name(self):
        for p in ("eboot.bin", "a/EBOOT.ELF", "x/libc.prx", "data/PS4/game.cpk", "sce_sys/param.sfo", "j.pkg",
                  "v.mp4", "keystone", "boot-linked.bin", "victory.nro", "s/map01_shader.srd", "out/log.txt",
                  "generated/game_001.c", "shaders/a.spv", "jogo + update/leia.txt"):
            self.assertIsNotNone(check_repo.problem(p, b"texto", 5), p)

    def test_blocked_by_content(self):
        for head in (b"\x7fELF\x02\x01", b"\x4f\x15\x3d\x1d\x00", b"\x7fCNT\x00", b"CPK \xff\x00", b"\x00PSF\x01\x01",
                     b"\x00\x00\x00\x20ftypmp42", b"\0" * 16 + b"NRO0", b"@UTF\x00", b"DKSH\x00"):
            self.assertIsNotNone(check_repo.problem("docs/nota.txt", head, 40), head)

    def test_blocked_by_size(self):
        self.assertIsNotNone(check_repo.problem("docs/a.txt", b"a", check_repo.MAX_SIZE + 1))

    def test_images_only_in_their_folder(self):
        png = b"\x89PNG\r\n\x1a\n"
        self.assertIsNotNone(check_repo.problem("shareoverlayimage_US.png", png, 65748))
        self.assertIsNotNone(check_repo.problem("docs/nota.txt", png, 65748))
        self.assertIsNone(check_repo.problem("docs/imagens/menu.png", png, 65748))

    def test_allowed(self):
        for p in ("README.md", "src/event_flag.c", "tools/check_repo.py", ".gitignore", "docs/INSTALAR.md"):
            self.assertIsNone(check_repo.problem(p, b"# texto", 100), p)


class Message(unittest.TestCase):
    def test_tool_credit_is_blocked(self):
        for m in ("x\n\nCo-Authored-By: Claude Opus <noreply@anthropic.com>", "x\n\nGenerated with [Claude Code](u)",
                  "x\n\nco-authored-by: claude <a@b>"):
            self.assertIsNotNone(check_repo.bad_message(m), m)

    def test_people_are_allowed(self):
        self.assertIsNone(check_repo.bad_message("Event flags adaptadas do gr2_pc\n\nCo-Authored-By: Ana <a@b.c>"))


class RealCommit(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="victory-test-"))
        for d in ("tools", ".githooks"):
            shutil.copytree(ROOT / d, self.dir / d, ignore=shutil.ignore_patterns("__pycache__"))
        self.git("init", "-q")
        self.git("config", "core.hooksPath", ".githooks")
        self.git("config", "user.name", "Teste")
        self.git("config", "user.email", "teste@example.invalid")

    def tearDown(self):
        def retry(fn, path, _):
            os.chmod(path, 0o700)
            fn(path)
        shutil.rmtree(self.dir, onexc=retry)

    def git(self, *a):
        return subprocess.run(["git", *a], cwd=self.dir, capture_output=True, text=True, encoding="utf-8", errors="replace")

    def test_disguised_file_stops_the_commit(self):
        (self.dir / "anotação do jogo.txt").write_bytes(b"\x7fELF\x02\x01\x01")
        self.git("add", "-A")
        r = self.git("commit", "-m", "teste")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("ELF", r.stdout + r.stderr)

    def test_staged_content_is_what_counts(self):
        f = self.dir / "nota.txt"
        f.write_bytes(b"CPK \xff\x00")
        self.git("add", "nota.txt")
        f.write_bytes(b"limpo")
        self.assertNotEqual(self.git("commit", "-m", "teste").returncode, 0)

    def test_clean_commit_passes_and_tool_credit_fails(self):
        (self.dir / "nota.txt").write_text("limpo", encoding="utf-8")
        self.git("add", "nota.txt")
        self.assertNotEqual(self.git("commit", "-m", "x\n\nCo-Authored-By: Claude <a@b>").returncode, 0)
        r = self.git("commit", "-m", "primeiro")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main()
