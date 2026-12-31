"""The runtime and its launch tools leave system settings to the host."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OVERRIDE = re.compile(
    r'\breg(?:\.exe)?\s+(?:add|delete|import|copy|restore)\b|'
    r'\bReg(?:CreateKey|SetValue|SetKeyValue|DeleteKey|DeleteValue|DeleteTree)\w*\s*\(|'
    r'winreg\.(?:CreateKey|Delete|SetValue)|Registry\.SetValue|'
    r'(?:New|Remove|Set)-Item(?:Property)?[^\n;]*(?:HKLM|HKCU|HKEY_|Registry::)|'
    r'\b(?:Set-MpPreference|Add-MpPreference|Set-Service|setx)\s|'
    r'NvAPI_D3D_SetSleepMode|NVAPI_D3D_SET_SLEEP_MODE|0xAC1CA9E0|SetStablePowerState|'
    r'(?:PROCESS|THREAD)_POWER_THROTTLING_EXECUTION_SPEED|PowerSetActiveScheme|'
    r'PowerWrite(?:AC|DC)ValueIndex|PowerSetRequest|ES_(?:DISPLAY|SYSTEM)_REQUIRED|'
    r'nvmlDeviceSet\w*(?:Clock|Power)|ADL\d?_Overdrive|gamemode_request_start|'
    r'gamemoderun|powerprofilesctl\s+set|powercfg[^\n;]*(?:setactive|set\w*valueindex|[/-]s\s)|'
    r'nvidia-smi[^\n;]*(?:--(?:lock-|power-limit|applications-clocks)|-(?:lgc|lmc|ac|pl)[ =])|'
    r'(?:ABOVE_NORMAL|HIGH|REALTIME)_PRIORITY_CLASS|'
    r'\.PriorityClass\s*=\s*\W*(?:AboveNormal|High|RealTime)', re.I)


def violations(path, source):
    for number, line in enumerate(source.splitlines(), 1):
        if path.suffix == '.patch' and not line.startswith('+'):
            continue
        if OVERRIDE.search(line):
            yield f'{path}:{number}'


class HostPerformance(unittest.TestCase):
    def test_host_policy(self):
        errors = []
        for folder in ('src', 'patches', 'scripts', 'tools', 'cmake', 'launcher', '.github/workflows'):
            for path in (ROOT / folder).rglob('*'):
                if path.suffix.lower() in {'.c', '.cpp', '.cc', '.h', '.hpp', '.py', '.ps1',
                                           '.bat', '.cmd', '.sh', '.patch', '.cmake', '.mm', '.yml', '.yaml'}:
                    errors.extend(violations(path.relative_to(ROOT), path.read_text(encoding='utf-8')))
        self.assertEqual(errors, [], 'Remove host configuration overrides')

    def test_detect_overrides_but_allow_measurement(self):
        patch = Path('runtime.patch')
        for line in ('+reg add "$key" /v DumpFolder', '+RegSetValueExW(key, name, 0, type, data, size);',
                     '+winreg.CreateKey(root, path)', '+query(0xAC1CA9E0);', '+device->SetStablePowerState(TRUE);',
                     '+state.ControlMask=PROCESS_POWER_THROTTLING_EXECUTION_SPEED;',
                     '+creationflags=sp.ABOVE_NORMAL_PRIORITY_CLASS', '+powercfg /setactive scheme_min'):
            self.assertEqual(list(violations(patch, line)), ['runtime.patch:1'])
        allowed = ('-NVAPI_D3D_SET_SLEEP_MODE\n+winreg.QueryValueEx(key, name)\n+powercfg /getactivescheme\n'
                   '+nvidia-smi --query-gpu=clocks.gr\n+timeBeginPeriod(1);')
        self.assertEqual(list(violations(patch, allowed)), [])
