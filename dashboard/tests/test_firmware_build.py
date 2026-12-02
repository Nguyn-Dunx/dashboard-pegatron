import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Event
from contextlib import closing
import unittest
from unittest.mock import patch

from fastapi.testclient import TestClient

from app import app
from firmware_build import ARTIFACT, FirmwareBuilder
from storage import Store


class BuildTests(unittest.TestCase):
    def setUp(self):
        directory = TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.builder = FirmwareBuilder(self.root)
        self.addCleanup(self.builder.close)

    @staticmethod
    def commands(root, directory, env, artifact=True):
        return [
            [sys.executable, "-u", "-c", "print('Configure OK')"],
            [sys.executable, "-u", "-c",
             "from pathlib import Path; import sys; print('Compile OK'); Path(sys.argv[1]).write_bytes(b'UF2')"
             if artifact else "print('No UF2 generated')", str(directory / ARTIFACT)],
        ]

    def test_build_api_reports_logs_and_serves_fresh_artifact(self):
        release = Event()

        def queued_commands(root, directory, env):
            if not release.wait(timeout=5):
                raise OSError("Test did not start the event stream")
            return self.commands(root, directory, env)

        async def loopback(scope, receive, send):
            if scope["type"] == "http":
                scope = dict(scope, client=("127.0.0.1", 50000))
            await app(scope, receive, send)

        with patch.dict(os.environ, {"PEGATRON_DB": str(self.root / "test.sqlite3")}), \
             patch("firmware_build.build_commands", side_effect=queued_commands), \
             TestClient(loopback, base_url="http://127.0.0.1") as client:
            app.state.firmware_builder = self.builder
            url = "/api/firmware/build"
            self.assertEqual(client.get(url).json()["state"], "idle")
            self.assertEqual(client.post(url, headers={"Origin": "http://other"}).status_code, 403)
            started = client.post(url)
            self.assertEqual(started.status_code, 202)
            job_url = url + "/" + started.json()["id"]
            try:
                self.assertEqual(client.post(url).status_code, 409)
                self.assertEqual(client.get(job_url + "/uf2").status_code, 404)
            finally:
                release.set()
            stream = client.get(job_url + "/events")
            self.assertIn("text/event-stream", stream.headers["content-type"])
            last = json.loads([line[6:] for line in stream.text.splitlines() if line.startswith("data: ")][-1])
            self.assertEqual(last["state"], "success")
            self.assertIn("Compile OK", last["lines"])
            self.assertEqual(client.get(job_url + "/uf2").content, b"UF2")

    def test_success_without_uf2_cannot_replace_previous_file(self):
        self.builder.output.mkdir()
        self.builder.artifact.write_bytes(b"Previous UF2")

        def commands_without_artifact(root, directory, env):
            return self.commands(root, directory, env, artifact=False)

        with patch("firmware_build.build_commands", side_effect=commands_without_artifact):
            self.builder.start()
            self.builder.worker.join(timeout=5)
        job = self.builder.snapshot()
        self.assertEqual(job["state"], "failed")
        self.assertIn("thiếu", job["message"])
        self.assertIsNone(job["artifact"])
        self.assertEqual(self.builder.artifact.read_bytes(), b"Previous UF2")


class SortingTimeTests(unittest.TestCase):
    def test_counts_live_sorting_intervals_in_the_run_only(self):
        with TemporaryDirectory() as directory:
            store = Store(Path(directory) / "test.sqlite3")
            with closing(store.db):
                samples = [
                    (1, "first", 1, 1, "sorting"), (2, "first", 2, 0, "sorting"),
                    (3, "first", 3, 0, "idle"), (4, "first", 4, 0, "sorting"),
                    (10, "first", 5, 1, "sorting"), (11, "first", 6, 0, "sorting"),
                    (12, "second", 1, 1, "sorting"), (13, "second", 2, 0, "idle"),
                ]
                store.db.executemany("INSERT INTO samples(at,boot_id,seq,gap,payload) VALUES(?,?,?,?,?)",
                                     ((at, boot, seq, gap, json.dumps({"mode": mode}))
                                      for at, boot, seq, gap, mode in samples))
                run = store.start_run("Lượt thử", 1.5)
                self.assertEqual(store.sorting_seconds(run, 16), 3.5)
                ended = store.end_run(run["id"], 11)
                self.assertEqual(store.sorting_seconds(ended, 16), 2.5)
