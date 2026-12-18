"""离线检查冒烟测试的恢复逻辑，不访问设备。"""
import unittest
from unittest.mock import patch

import smoke_test


class FakeClock:
    def __init__(self, auto=False):
        self.state = dict(online=True, wifiPhase='online', wxPhase='ok', temp=20,
                          locating=False, city='北京', disp='朝阳区', scene=4, sceneAuto=auto)
        self.initial = self.state.copy()
        self.fail_at = None
        self.fail_cleanup = False
        self.changes = []

    def __call__(self, path, data=None, expected=200):
        if path == 'status':
            return self.state.copy()
        self.changes.append(path)
        if path == 'scene':
            value = data['v']
            if value == '9':
                assert expected == 400
                return
            self.state['sceneAuto'] = value == 'auto'
            if value != 'auto':
                self.state['scene'] = int(value)
        elif path == 'city':
            if self.fail_cleanup and 'disp' in data:
                raise OSError('offline')
            self.state.update(city=data['city'], disp=data.get('disp', data['city']))
        elif path == 'locate':
            if expected == 429:
                return
            if self.fail_at == 'timeout':
                self.state['locating'] = True
            else:
                self.state.update(city='上海', disp='上海')
        else:
            raise AssertionError(path)
        if self.fail_at == path:
            self.fail_at = None
            raise KeyboardInterrupt


class SmokeRestoreTests(unittest.TestCase):
    def check_settings(self, device):
        keys = ['city', 'disp', 'sceneAuto']
        if not device.initial['sceneAuto']:
            keys.append('scene')
        for key in keys:
            self.assertEqual(device.state[key], device.initial[key])

    def test_success(self):
        for auto in (True, False):
            device = FakeClock(auto)
            smoke_test.run(device)
            self.check_settings(device)

    def test_interrupt(self):
        for path in ('scene', 'city', 'locate'):
            with self.subTest(path=path):
                device = FakeClock()
                device.fail_at = path
                with self.assertRaises(KeyboardInterrupt):
                    smoke_test.run(device)
                self.check_settings(device)

    def test_timeout(self):
        device = FakeClock()
        device.fail_at = 'timeout'
        with patch.object(smoke_test.time, 'monotonic', side_effect=[0, 1, 45]):
            with self.assertRaisesRegex(RuntimeError, '定位超时'):
                smoke_test.run(device)
        self.check_settings(device)

    def test_cleanup_continues_after_error(self):
        device = FakeClock()
        device.fail_cleanup = True
        with self.assertRaisesRegex(RuntimeError, '恢复请求失败'):
            smoke_test.run(device)
        self.assertEqual(device.changes[-1], 'scene')
        self.assertEqual(device.state['scene'], device.initial['scene'])

    def test_busy(self):
        device = FakeClock()
        device.state['locating'] = True
        with self.assertRaises(RuntimeError):
            smoke_test.run(device)
        self.assertEqual(device.changes, [])


if __name__ == '__main__':
    unittest.main()
