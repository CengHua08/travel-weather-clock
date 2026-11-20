# 预下载 esp32:esp32 平台所有 Windows 工具链到 arduino-cli staging 目录
# 用法: python -I fetch_esp32_tools.py <index.json> <staging/packages 目录>
# 特性: 断点续传(-C -) + 无限重试 + 下载后按 size 校验
import json, os, subprocess, sys

idx_path, staging = sys.argv[1], sys.argv[2]
d = json.load(open(idx_path, encoding='utf-8'))
pkg = d['packages'][0]
core = [c for c in pkg['platforms'] if c['name'] == 'esp32'][0]
tools = {(t['name'], t['version']): t for t in pkg['tools']}  # 同名多版本，按精确版本取
os.makedirs(staging, exist_ok=True)

todo = []
for td in core['toolsDependencies']:
    if td['packager'] != 'esp32':  # dfu-util 等来自 arduino 官方索引，直连可达
        print('SKIP(other packer)', td['name']); continue
    t = tools[(td['name'], td['version'])]
    sysm = [s for s in t['systems'] if s['host'] == 'x86_64-mingw32'] or \
           [s for s in t['systems'] if 'mingw' in s['host']]
    if not sysm:
        print('SKIP(no win)', td['name']); continue
    s = sysm[0]
    todo.append((s['archiveFileName'], s['url'], int(s['size'])))

fail = []
for fn, url, size in todo:
    out = os.path.join(staging, fn)
    have = os.path.getsize(out) if os.path.exists(out) else 0
    if have == size:
        print('OK', fn, f'{size/1e6:.0f}MB'); continue
    if have > size:
        print('TRUNCATE oversized partial', fn); out_f = open(out, 'wb')
        out_f.truncate(0); out_f.close(); have = 0
    print(f'GET {fn}  {have/1e6:.0f}/{size/1e6:.0f}MB  {url[:80]}')
    rc = subprocess.call(['curl', '-sL', '--retry', '30', '--retry-all-errors',
                          '--retry-delay', '2', '--connect-timeout', '20',
                          '-C', '-', '-o', out, url])
    if os.path.getsize(out) != size:
        print('SIZE MISMATCH', fn, os.path.getsize(out), '!=', size); fail.append(fn)

if fail:
    print('FAILED:', fail); sys.exit(1)
print('ALL_TOOLS_READY')
