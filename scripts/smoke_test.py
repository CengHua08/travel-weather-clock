"""联网冒烟测试。仅对已完成配网的设备运行，退出前恢复原有设置。"""
import argparse
import json
import signal
import sys
import time
from urllib.error import HTTPError
from urllib.parse import urlencode
from urllib.request import ProxyHandler, build_opener


def client(host):
    opener = build_opener(ProxyHandler({}))

    def api(path, data=None, expected=200):
        body = None if data is None else urlencode(data).encode('ascii')
        try:
            response = opener.open(f'http://{host}/api/{path}', data=body, timeout=8)
        except HTTPError as exc:
            response = exc
        with response:
            result = json.load(response)
            if response.code != expected or (data is not None and result.get('ok') != int(expected == 200)):
                raise RuntimeError(f'{path} HTTP {response.code} {result.get("msg", "")}')
            if path == 'city' and '保存失败' in result.get('msg', ''):
                raise RuntimeError(result['msg'])
            return result

    return api


def wait_for(api, condition, label, timeout=40):
    end = time.monotonic() + timeout
    while True:
        state = api('status')
        if condition(state):
            return state
        if time.monotonic() >= end:
            raise RuntimeError(f'{label}超时')
        time.sleep(1)


def run(api):
    original = api('status')
    if not original['online'] or original['wifiPhase'] != 'online' or original['locating']:
        raise RuntimeError('请在设备联网且定位结束后测试')
    if original['wxPhase'] != 'ok' or original['temp'] == -99:
        raise RuntimeError('请等待首次天气刷新成功')
    city = {key: original[key] for key in ('city', 'disp')}
    scene = 'auto' if original['sceneAuto'] else str(original['scene'])
    print('PASS 设备在线，天气有效')
    changed_city = False
    try:
        for value in ('3', '5'):
            api('scene', {'v': value})
            state = api('status')
            if state['sceneAuto'] or state['scene'] != int(value):
                raise RuntimeError('场景预览未生效')
        api('scene', {'v': '9'}, expected=400)
        api('scene', {'v': 'auto'})
        if not api('status')['sceneAuto']:
            raise RuntimeError('恢复自动场景失败')
        print('PASS 场景预览、非法参数与自动联动')

        target = '北京' if city['city'] != '北京' else '湘潭'
        changed_city = True  # 请求已发出但响应丢失时也必须恢复
        api('city', {'city': target})
        wait_for(api, lambda s: s['city'] == target and s['wxPhase'] == 'ok' and s['temp'] != -99, '刷新天气')
        print('PASS 城市切换与天气刷新')
        api('locate', {})
        api('locate', {}, expected=429)
        wait_for(api, lambda s: not s['locating'], '定位')
        print('PASS 定位受理和限流')
    finally:
        # 即使定位超时，重新保存也会推进 cfgVer，使在途定位失效。
        errors = []
        for path, data in [('city', city), ('scene', {'v': scene})]:
            if path == 'city' and not changed_city:
                continue
            try:
                api(path, data)
            except Exception as exc:
                errors.append(f'{path} {exc}')
        if errors:
            raise RuntimeError('恢复请求失败，请检查设备设置 ' + ', '.join(errors))
        state = api('status')
        if (any(state[k] != v for k, v in city.items()) or state['sceneAuto'] != original['sceneAuto']
                or (scene != 'auto' and state['scene'] != original['scene'])):
            raise RuntimeError('原配置恢复校验失败，请检查设备设置')
        print('PASS 已恢复城市、显示名和场景')


def interrupt(signum, frame):
    raise KeyboardInterrupt


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('host', help='已联网设备的 IP 地址')
    args = parser.parse_args()
    signal.signal(signal.SIGTERM, interrupt)
    try:
        run(client(args.host))
    except KeyboardInterrupt:
        sys.exit('测试中断')
    except Exception as error:
        sys.exit(f'FAIL {error}')
    print('冒烟测试全部通过')
