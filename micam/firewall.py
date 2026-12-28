"""Windows Firewall helper for the local go2rtc engine."""

from __future__ import annotations

import logging
import os
import subprocess
import tempfile
from pathlib import Path

log = logging.getLogger(__name__)

CREATE_NO_WINDOW = 0x08000000 if os.name == "nt" else 0


class Firewall:
    RULE_NAME = "MiCam Viewer (go2rtc)"

    def __init__(self, exe_path: Path):
        self.exe = Path(exe_path).resolve()

    def is_present(self) -> bool:
        if os.name != "nt":
            return False
        try:
            result = subprocess.run(
                ["netsh", "advfirewall", "firewall", "show", "rule", f"name={self.RULE_NAME}"],
                capture_output=True,
                timeout=10,
                creationflags=CREATE_NO_WINDOW,
            )
        except (OSError, subprocess.SubprocessError):
            return False
        return result.returncode == 0

    def allow(self) -> tuple[bool, str]:
        if os.name != "nt":
            return False, "Windows Firewall is only available on Windows."
        if self.is_present():
            return True, "The firewall rule already exists."

        def ps_quote(value: str) -> str:
            return "'" + value.replace("'", "''") + "'"

        script = "\n".join(
            [
                "$ErrorActionPreference = 'Stop'",
                "$netsh = Join-Path $env:SystemRoot 'System32\\netsh.exe'",
                "$ruleArgs = @(",
                "  'advfirewall', 'firewall', 'add', 'rule',",
                f"  {ps_quote('name=' + chr(34) + self.RULE_NAME + chr(34))},",
                "  'dir=in', 'action=allow',",
                f"  {ps_quote('program=' + chr(34) + str(self.exe) + chr(34))},",
                "  'enable=yes', 'profile=any'",
                ")",
                "try {",
                "  $p = Start-Process -FilePath $netsh -ArgumentList $ruleArgs -Verb RunAs -WindowStyle Hidden -Wait -PassThru",
                "  exit $p.ExitCode",
                "} catch {",
                "  Write-Error $_.Exception.Message",
                "  exit 1223",
                "}",
                "",
            ]
        )
        script_path = None
        try:
            with tempfile.NamedTemporaryFile("w", suffix=".ps1", delete=False, encoding="utf-8-sig") as handle:
                handle.write(script)
                script_path = handle.name
            result = subprocess.run(
                [
                    "powershell",
                    "-NoProfile",
                    "-ExecutionPolicy",
                    "Bypass",
                    "-File",
                    script_path,
                ],
                capture_output=True,
                timeout=180,
                creationflags=CREATE_NO_WINDOW,
            )
        except (OSError, subprocess.SubprocessError) as exc:
            log.warning("Firewall elevation failed: %s", exc)
            return False, "Could not start the Windows Firewall command."
        finally:
            if script_path:
                try:
                    os.unlink(script_path)
                except OSError:
                    pass

        if result.returncode == 0 and self.is_present():
            return True, "The firewall rule was added."
        if result.returncode == 1223:
            return False, "Administrator approval was cancelled."
        detail = (result.stderr or result.stdout or b"").decode("utf-8", "replace").strip()
        detail = " ".join(detail.split())[:200]
        log.warning("Firewall rule failed rc=%s detail=%s", result.returncode, detail)
        return False, detail or f"The firewall rule could not be added (exit {result.returncode})."
