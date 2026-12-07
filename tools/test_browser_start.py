import threading
import unittest
from unittest.mock import Mock, patch

from workers.browser.render import wait_for_windows_devtools


class BrowserStartTest(unittest.TestCase):
    def test_waits_for_unlocked_complete_address(self):
        route = "/devtools/browser/01234567-89ab-4def-8abc-0123456789ab"
        endpoint = Mock()
        endpoint.read_text.side_effect = [
            FileNotFoundError(),
            PermissionError(),
            "60130\n/devtools/browser/0123",
            f"60130\n{route}",
        ]
        process = Mock()
        process.poll.return_value = None
        self.assertEqual(wait_for_windows_devtools(endpoint, process, threading.Event()), (60130, route))
        self.assertEqual(endpoint.read_text.call_count, 4)

    def test_cancellation_skips_endpoint(self):
        stopped = threading.Event()
        stopped.set()
        endpoint = Mock()
        self.assertIsNone(wait_for_windows_devtools(endpoint, Mock(), stopped))
        endpoint.read_text.assert_not_called()

    def test_process_exit_reports_start_failure(self):
        process = Mock()
        process.poll.return_value = 1
        with self.assertRaisesRegex(RuntimeError, "did not start its rendering connection"):
            wait_for_windows_devtools(Mock(), process, threading.Event())

    def test_permission_error_has_existing_deadline(self):
        process = Mock()
        process.poll.return_value = None
        endpoint = Mock()
        endpoint.read_text.side_effect = PermissionError()
        with patch("workers.browser.render.time.monotonic", side_effect=[0, 1, 20]):
            with self.assertRaisesRegex(RuntimeError, "did not start its rendering connection"):
                wait_for_windows_devtools(endpoint, process, threading.Event())
        endpoint.read_text.assert_called_once_with(encoding="ascii")
