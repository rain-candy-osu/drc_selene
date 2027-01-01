#!/usr/bin/env python3
"""Host check of kernel/src/input.c: failed or empty reads let go of the buttons, sticks and touch."""
import os, subprocess, tempfile
src = open(os.path.join(os.path.dirname(__file__), '../../kernel/src/input.c')).read()
start = src.index('static void input_release')
fn = src[start:src.index('static void input_task')]
c = '''#include <assert.h>
#include <string.h>
static unsigned char input_report[128], uic_report[128]; static unsigned input_seq;
''' + fn + '''int main(void) {
    memset(input_report, 0xff, 128); input_release();
    assert(!input_report[2] && !input_report[3] && !input_report[80] && input_report[4] == 0x40);
    assert(input_report[6] == 0 && input_report[7] == 8 && input_report[13] == 8 && input_report[14] == 0xff);
    assert(!input_report[36] && !input_report[75] && input_report[76] == 0xff && input_seq == 1);
    uic_report[0] = 0x28; uic_report[127] = 0xd7; input_take();   /* (as read from the pad) */
    assert(input_report[7] == 8 && input_report[13] == 8);
    uic_report[2] = 0x80; uic_report[7] = 8; input_take();
    assert(input_report[2] == 0x80 && input_report[9] == 0);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    open(d + '/t.c', 'w').write(c)
    subprocess.run(['cc', '-Wall', '-o', d + '/t', d + '/t.c'], check=True)
    subprocess.run([d + '/t'], check=True)
print('ok: a failing input chip leaves nothing held')
