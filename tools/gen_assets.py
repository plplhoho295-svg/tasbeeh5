#!/usr/bin/env python3
"""Pre-renders Arabic text, digits and icons into 4-bit alpha bitmaps (src/assets.h).
Needs Pillow with libraqm (Arabic shaping). Fonts: Tajawal and Amiri (SIL OFL)."""
import json, math, os
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
def font(name, size): return ImageFont.truetype(os.path.join(HERE, name), size)
MED, BOLD, NASKH = 'Tajawal_500Medium.ttf', 'Tajawal_700Bold.ttf', 'Amiri_400Regular.ttf'
AR = dict(direction='rtl', language='ar')

out, arrays = [], {}
def pack(name, im):
    w, h = im.size
    px = im.load()
    data = []
    for y in range(h):
        for x in range(0, w, 2):
            a = (px[x, y] + 8) // 17
            b = (px[x + 1, y] + 8) // 17 if x + 1 < w else 0
            data.append((a << 4) | b)
    out.append('static const uint8_t d_%s[] = {%s};' % (name, ','.join(map(str, data))))
    out.append('static const Img %s = {%d, %d, d_%s};' % (name, w, h, name))

def text(s, f, kw=AR):
    """One line, cropped horizontally; the height is the same for every string of a font."""
    asc, desc = f.getmetrics()
    pad = f.size // 3                      # room for hamza and dots above the ascender
    h = asc + desc + 2 * pad
    im = Image.new('L', (600, h), 0)
    ImageDraw.Draw(im).text((300, pad + asc), s, font=f, fill=255, anchor='ms', **kw)
    l, _, r, _ = im.getbbox()
    return im.crop((l, 0, r, h))

def label(name, s, fname, size): pack(name, text(s, font(fname, size)))
def group(array, strings, fname, size):
    names = []
    for i, s in enumerate(strings):
        label('%s%d' % (array, i), s, fname, size)
        names.append('&%s%d' % (array, i))
    out.append('static const Img *const %s[] = {%s};' % (array, ', '.join(names)))

group('PRAYER', ['الفجر', 'الشروق', 'الظهر', 'العصر', 'المغرب', 'العشاء'], BOLD, 17)
group('DAY', ['الأحد', 'الاثنين', 'الثلاثاء', 'الأربعاء', 'الخميس', 'الجمعة', 'السبت'], BOLD, 15)
group('HMONTH', ['محرم', 'صفر', 'ربيع الأول', 'ربيع الآخر', 'جمادى الأولى', 'جمادى الآخرة', 'رجب',
                 'شعبان', 'رمضان', 'شوال', 'ذو القعدة', 'ذو الحجة'], MED, 14)
group('GMONTH', ['يناير', 'فبراير', 'مارس', 'أبريل', 'مايو', 'يونيو', 'يوليو', 'أغسطس', 'سبتمبر',
                 'أكتوبر', 'نوفمبر', 'ديسمبر'], MED, 14)
group('CITY', ['طرابلس', 'بنغازي', 'مصراتة', 'الزاوية', 'سبها'], BOLD, 19)
group('DHIKR', ['سبحان الله', 'الحمد لله', 'الله أكبر', 'أستغفر الله'], BOLD, 19)
group('NAV', ['المواقيت', 'التسبيح', 'الأذكار', 'الإعدادات'], MED, 11)
group('SET', ['المدينة', 'ضبط الوقت والتاريخ', 'مزامنة من الهاتف', 'تعديل المواقيت',
              'التاريخ الهجري', 'معايرة اللمس'], BOLD, 15)
group('FIELD', ['السنة', 'الشهر', 'اليوم', 'الساعة', 'الدقيقة'], BOLD, 15)

for name, s, f, size in [
    ('T_AM', 'ص', BOLD, 15), ('T_PM', 'م', BOLD, 15), ('T_REMAIN', 'بقي على أذان', BOLD, 15),
    ('T_REMAIN_SUN', 'بقي على', BOLD, 15), ('T_TASBEEH', 'المسبحة', BOLD, 20),
    ('T_ADHKAR', 'الأذكار', BOLD, 20), ('T_SETTINGS', 'الإعدادات', BOLD, 20),
    ('T_MORNING', 'أذكار الصباح', BOLD, 20), ('T_EVENING', 'أذكار المساء', BOLD, 20),
    ('T_RESET', 'تصفير', BOLD, 15), ('T_SURE', 'تأكيد؟', BOLD, 15), ('T_GOAL', 'الهدف', BOLD, 15),
    ('T_NOLIMIT', 'بلا حد', MED, 14), ('T_DONE', 'اكتمل', MED, 14), ('T_TAP', 'اضغط للعد', MED, 14),
    ('T_MORE', 'تابع القراءة', BOLD, 14), ('T_FINISHED', 'تقبل الله منك', BOLD, 22),
    ('T_BACK', 'رجوع', BOLD, 15), ('T_SAVE', 'حفظ', BOLD, 15), ('T_TIMENOW', 'حان الآن وقت صلاة', BOLD, 19),
    ('T_SETTIME', 'اضبط الوقت أولا', BOLD, 15), ('T_TOUCH', 'المس العلامة', BOLD, 17),
    ('T_SYNC1', 'من هاتفك اتصل بشبكة', MED, 16), ('T_SYNC2', 'ثم افتح في المتصفح', MED, 16),
    ('T_SYNCOK', 'تم ضبط الوقت', BOLD, 19)]:
    label(name, s, f, size)

# digits and punctuation, drawn glyph by glyph at run time
CHARS = '0123456789:/-+.'
for tag, fname, size in [('S', MED, 14), ('M', BOLD, 18), ('L', BOLD, 28), ('X', BOLD, 74)]:
    f = font(fname, size)
    asc, desc = f.getmetrics()
    names = []
    for i, c in enumerate(CHARS):
        im = Image.new('L', (max(1, round(f.getlength(c))), asc + desc), 0)
        ImageDraw.Draw(im).text((0, asc), c, font=f, fill=255, anchor='ls')
        pack('G%s%d' % (tag, i), im)
        names.append('&G%s%d' % (tag, i))
    out.append('static const Img *const FONT_%s[] = {%s};' % (tag, ', '.join(names)))

# ---- icons (original drawings, rendered at 4x then smoothed) ----
def icon(name, size, paint):
    k = 4 * size / 24.0
    im = Image.new('L', (size * 4, size * 4), 0)
    d = ImageDraw.Draw(im)
    S = lambda *v: [x * k for x in v]
    paint(d, S, k)
    pack(name, im.resize((size, size), Image.LANCZOS))

def clock(d, S, k):
    d.ellipse(S(2, 2, 22, 22), outline=255, width=int(2.2 * k))
    d.line(S(12, 6.5, 12, 12.5, 16.5, 14.5), fill=255, width=int(2.2 * k), joint='curve')
def beads(d, S, k):
    for i in range(9):
        a = math.radians(i * 36 + 126)
        x, y = 12 + 7.8 * math.cos(a), 10 + 7.8 * math.sin(a)
        d.ellipse(S(x - 2.2, y - 2.2, x + 2.2, y + 2.2), fill=255)
    d.line(S(12, 18, 12, 23), fill=255, width=int(1.8 * k))
def book(d, S, k):
    d.polygon(S(1.5, 4, 11, 6, 11, 21, 1.5, 18.5), fill=255)
    d.polygon(S(22.5, 4, 13, 6, 13, 21, 22.5, 18.5), fill=255)
def gear(d, S, k):
    for i in range(8):
        a = math.radians(i * 45)
        d.line(S(12, 12, 12 + 10.5 * math.cos(a), 12 + 10.5 * math.sin(a)), fill=255, width=int(3.6 * k))
    d.ellipse(S(4.5, 4.5, 19.5, 19.5), fill=255)
    d.ellipse(S(9, 9, 15, 15), fill=0)
def rays(d, S, k, cx, cy, r0, r1, angles):
    for a in angles:
        c, s = math.cos(math.radians(a)), math.sin(math.radians(a))
        d.line(S(cx + r0 * c, cy + r0 * s, cx + r1 * c, cy + r1 * s), fill=255, width=int(2 * k))
def sun(d, S, k):
    d.ellipse(S(7, 7, 17, 17), fill=255)
    rays(d, S, k, 12, 12, 7.5, 11, range(0, 360, 45))
def sunrise(d, S, k):
    d.pieslice(S(6, 11, 18, 23), 180, 360, fill=255)
    d.line(S(1.5, 20, 22.5, 20), fill=255, width=int(2 * k))
    rays(d, S, k, 12, 17, 8.5, 12, [180 + a for a in (20, 55, 90, 125, 160)])
def sunset(d, S, k):
    d.pieslice(S(6, 11, 18, 23), 180, 360, fill=255)
    d.line(S(1.5, 20, 22.5, 20), fill=255, width=int(2 * k))
    d.line(S(12, 1.5, 12, 8.5), fill=255, width=int(2.4 * k))
    d.polygon(S(8.5, 5.5, 15.5, 5.5, 12, 10), fill=255)
def moon(d, S, k):
    d.ellipse(S(3, 3, 21, 21), fill=255)
    d.ellipse(S(9, 0, 25, 16), fill=0)
def dawn(d, S, k):
    d.ellipse(S(3, 4, 19, 20), fill=255)
    d.ellipse(S(8.5, 1, 22.5, 15), fill=0)
    d.ellipse(S(17, 13, 21, 17), fill=255)
def mosque(d, S, k):
    d.pieslice(S(4, 6, 18, 20), 180, 360, fill=255)
    d.rectangle(S(4, 13, 18, 22), fill=255)
    d.pieslice(S(8.5, 15.5, 13.5, 21.5), 180, 360, fill=0)
    d.rectangle(S(8.5, 18.5, 13.5, 22), fill=0)
    d.line(S(11, 6, 11, 2.5), fill=255, width=int(1.4 * k))
    d.rectangle(S(19.5, 7, 22.5, 22), fill=255)
    d.polygon(S(19.5, 7, 21, 3, 22.5, 7), fill=255)
def arrow(points):
    return lambda d, S, k: d.line(S(*points), fill=255, width=int(3 * k), joint='curve')

for n, p in [('I_CLOCK', clock), ('I_BEADS', beads), ('I_BOOK', book), ('I_GEAR', gear)]:
    icon(n, 24, p)
for i, p in enumerate([dawn, sunrise, sun, sun, sunset, moon]):
    icon('PI%d' % i, 18, p)
out.append('static const Img *const PRAYER_ICON[] = {&PI0,&PI1,&PI2,&PI3,&PI4,&PI5};')
icon('I_MOSQUE', 40, mosque)
icon('I_SUN_BIG', 40, sun)
icon('I_MOON_BIG', 40, moon)
icon('I_LEFT', 20, arrow((15, 4, 7, 12, 15, 20)))
icon('I_RIGHT', 20, arrow((9, 4, 17, 12, 9, 20)))
pack('T_SSID', text('Tasbeeh-HMI', font(BOLD, 20), {}))
pack('T_URL', text('192.168.4.1', font(BOLD, 20), {}))

# ---- adhkar: each one is a tall image, scrolled page by page ----
WIDTH, LINE = 224, 34
nf = font(NASKH, 19)
def paragraph(s):
    lines, cur = [], ''
    for word in s.split():
        trial = (cur + ' ' + word).strip()
        if cur and nf.getlength(trial, **AR) > WIDTH - 6:
            lines.append(cur)
            cur = word
        else:
            cur = trial
    lines.append(cur)
    im = Image.new('L', (WIDTH, LINE * len(lines)), 0)
    d = ImageDraw.Draw(im)
    for i, ln in enumerate(lines):
        d.text((WIDTH // 2, i * LINE + 23), ln, font=nf, fill=255, anchor='ms', **AR)
    return im

data = json.load(open(os.path.join(HERE, 'adhkar.json'), encoding='utf-8'))
cache = {}
out.append('struct Dhikr { const Img *img; uint8_t times; };')
for key in ('morning', 'evening'):
    rows = []
    for s, times in data[key]:
        if s not in cache:
            cache[s] = 'AZ%d' % len(cache)
            pack(cache[s], paragraph(s))
        rows.append('{&%s,%d}' % (cache[s], times))
    out.append('static const Dhikr %s[] = {%s};' % (key.upper(), ', '.join(rows)))
    out.append('static const int N_%s = %d;' % (key.upper(), len(rows)))
out.append('static const int ADHKAR_LINE = %d;' % LINE)

head = ['// GENERATED by tools/gen_assets.py - do not edit', '#pragma once', '#include <stdint.h>',
        'struct Img { uint16_t w, h; const uint8_t *data; };']
with open(os.path.join(HERE, '..', 'src', 'assets.h'), 'w') as f:
    f.write('\n'.join(head + out) + '\n')
