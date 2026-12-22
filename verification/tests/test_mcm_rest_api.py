"""MCM REST API interface testsuite.

Copyright Melexis N.V.

This product includes software developed at Melexis N.V. (https://www.melexis.com).

Melexis N.V. has provided this code according to LICENSE file attached to repository
"""
from http import HTTPStatus
import json
import ssl
import time
import pytest
import requests
from websockets.sync.client import connect


@pytest.mark.rest
def test_request_reboot(hostname):
    """Test if we can request a system reboot."""
    resp = requests.put(f"https://{hostname}/api/v1/system/reboot",
                        data={},
                        timeout=2,
                        verify=False)
    assert HTTPStatus.NO_CONTENT == resp.status_code
    time.sleep(5)  # allow MCM to reboot and re-connect to WiFi


@pytest.mark.rest
def test_identify(hostname):
    """Test if we can request the identification."""
    resp = requests.put(f"https://{hostname}/api/v1/system/identify",
                        data={},
                        timeout=2,
                        verify=False)
    assert HTTPStatus.NO_CONTENT == resp.status_code


@pytest.mark.rest
def test_read_device_information(hostname, git_version):
    """Test if we can read the MCM device information."""
    resp = requests.get(f"https://{hostname}/api/v1",
                        timeout=2,
                        verify=False)
    assert HTTPStatus.OK == resp.status_code
    data = resp.json()
    assert "Melexis Compact Master LIN" == data["model"], f"Invalid product name '{data['model']}'"
    assert git_version == data["firmware_version"], f"Expected version '{git_version}' but got '{data['firmware_version']}'"


@pytest.mark.rest
def test_read_system_wifi_configuration(hostname, serial_number):
    """Test if we can read the MCM system configuration."""
    resp = requests.get(f"https://{hostname}/api/v1/system/wifi",
                        timeout=2,
                        verify=False)
    assert HTTPStatus.OK == resp.status_code
    data = resp.json()
    assert serial_number == data["mac"], f"Expected version '{serial_number}' but got '{data['mac']}'"
    assert hostname == data["hostname"], f"Expected hostname '{hostname}' but got '{data['hostname']}'"


@pytest.mark.rest
@pytest.mark.parametrize(
    "malformed_hex",
    [
        ":01000100G0FE\n:0400000001020304F2\n:00000001FF\n",
        ":0100000401FA\n:0400000001020304F2\n:00000001FF\n",
        ":020000040000F9\n:0400000001020304F2\n:00000001FF\n",
    ],
)
@pytest.mark.parametrize("target_image", ["hexfile", "loader"])
def test_wss_linloader_rejects_malformed_hex(hostname, malformed_hex, target_image):
    """Test that wss_linloader_handler rejects malformed Intel HEX records in both hexfile and loader."""
    valid_hex = ":020000040000FA\n:0400000001020304F2\n:00000001FF\n"
    params = {
        "hexfile": malformed_hex if target_image == "hexfile" else valid_hex,
        "loader": malformed_hex if target_image == "loader" else valid_hex,
        "memory": "flash",
        "platform": "auto",
        "nad": 0x7F,
        "linbaud": 19200,
        "fastbaud": 115200,
        "nofast": False,
    }
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE

    with connect(f"wss://{hostname}/ws/v1", ssl=ctx) as ws:
        ws.send(
            json.dumps(
                {
                    "id": f"test-{target_image}",
                    "type": "command",
                    "payload": {
                        "endpoint": "linloader",
                        "command": "verify",
                        "params": params,
                    },
                }
            )
        )
        resp = json.loads(ws.recv(timeout=5))
        assert resp["type"] == "error", f"Expected error response for {target_image}, got {resp}"
        assert "File not loaded" in resp["payload"]["message"]


@pytest.mark.rest
def test_wss_power_out_telemetry(hostname):
    """Test that wss power_out control and status return switch state and telemetry."""
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE

    with connect(f"wss://{hostname}/ws/v1", ssl=ctx) as ws:
        try:
            ws.send(
                json.dumps(
                    {
                        "id": "pwr-on",
                        "type": "command",
                        "payload": {
                            "endpoint": "power_out",
                            "command": "control",
                            "params": {"switch_enable": True},
                        },
                    }
                )
            )
            resp = json.loads(ws.recv(timeout=5))
            assert resp["type"] == "ack", f"Expected ack response, got {resp}"
            payload = resp["payload"]
            assert payload["switch_enabled"] is True
            assert 11000 < payload["supply_voltage"] < 13000
            assert 11000 < payload["bus_voltage"] < 13000
            assert payload["slave_current"] >= 0

            ws.send(
                json.dumps(
                    {
                        "id": "pwr-status",
                        "type": "command",
                        "payload": {
                            "endpoint": "power_out",
                            "command": "status",
                        },
                    }
                )
            )
            resp = json.loads(ws.recv(timeout=5))
            assert resp["type"] == "ack", f"Expected ack response, got {resp}"
            payload = resp["payload"]
            assert payload["switch_enabled"] is True
            assert 11000 < payload["supply_voltage"] < 13000
            assert 11000 < payload["bus_voltage"] < 13000
            assert payload["slave_current"] >= 0
        finally:
            ws.send(
                json.dumps(
                    {
                        "id": "pwr-off",
                        "type": "command",
                        "payload": {
                            "endpoint": "power_out",
                            "command": "control",
                            "params": {"switch_enable": False},
                        },
                    }
                )
            )
            resp = json.loads(ws.recv(timeout=5))
            assert resp["type"] == "ack", f"Expected ack response, got {resp}"
            assert resp["payload"]["switch_enabled"] is False


