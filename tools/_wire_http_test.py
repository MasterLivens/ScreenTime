import io

def rd(p):
    s = io.open(p, encoding='utf-8', newline='').read()
    return s, ('\r\n' if '\r\n' in s else '\n')

def sub(p, a, b):
    s, nl = rd(p)
    A = nl.join(a)
    B = nl.join(b)
    if A not in s:
        print('MISS', p, a[0][:60])
        return
    s = s.replace(A, B, 1)
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
    print('ok', p)

CLOSE = ')'

sub('CMakeLists.txt',
    ['  src/core/blob.c', CLOSE],
    ['  src/core/blob.c', '  src/core/http.c', CLOSE])

sub('test/unit/CMakeLists.txt',
    ['    ${ST_ROOT}/src/core/blob.c', '  )'],
    ['    ${ST_ROOT}/src/core/blob.c', '    ${ST_ROOT}/src/core/http.c', '  )'])

sub('test/unit/CMakeLists.txt',
    ['  blob_test.c', '  platform_test.c'],
    ['  blob_test.c', '  http_test.c', '  platform_test.c'])

sub('test/run_unit.ps1',
    ["    'src/core/blob.c',"],
    ["    'src/core/blob.c',", "    'src/core/http.c',"])

sub('test/run_unit.ps1',
    ["    'test/unit/blob_test.c',"],
    ["    'test/unit/blob_test.c',", "    'test/unit/http_test.c',"])

sub('test/run_unit.sh',
    ['  src/core/blob.c \\'],
    ['  src/core/blob.c \\', '  src/core/http.c \\'])

sub('test/run_unit.sh',
    ['  test/unit/blob_test.c \\'],
    ['  test/unit/blob_test.c \\', '  test/unit/http_test.c \\'])

sub('test/unit/main.c',
    ['void BlobTestsRun(void);', 'void PlatformTestsRun(void);'],
    ['void BlobTestsRun(void);', 'void HttpTestsRun(void);', 'void PlatformTestsRun(void);'])

sub('test/unit/main.c',
    ['  BlobTestsRun();', '  PlatformTestsRun();'],
    ['  BlobTestsRun();', '  HttpTestsRun();', '  PlatformTestsRun();'])
