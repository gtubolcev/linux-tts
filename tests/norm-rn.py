#!/usr/bin/python3 -I
"""norm-rn.py TTS-NORM-TEST: the c engine (rn) in tts-norm.c.

Needs the rn data (cmorphy3-ru.bin, en-ipa.tsv, made by textnorm/cmorphy3/mkdict.py
and textnorm/rn/gen-ipa.py) in $RN_DATA; skipped without it.  Checks a few
known answers, that garbage and long texts come back (normalized or as they
were) within a time limit, and that missing data falls back to the helper.
"""
import os
import random
import subprocess
import sys

TEST = sys.argv[1]
DATA = os.environ.get("RN_DATA", "")
if not (os.path.exists(os.path.join(DATA, "cmorphy3-ru.bin"))
        and os.path.exists(os.path.join(DATA, "en-ipa.tsv"))):
    print("no rn data in $RN_DATA; skipped")
    sys.exit(77)

KNOWN = [
    ("В 2024 г. цена выросла на 5 % до 300 руб.",
     "В две тысячи двадцать четвёртом году цена выросла на пять процентов до трёхсот рублей."),
    ("Встреча 12.03.2025 в 14:30, ул. Ленина д. 5.",
     "Встреча двенадцатого марта две тысячи двадцать пятого года в четырнадцать тридцать,"
     " улица Ленина дом пять."),
    ("Ок. 5 тыс. человек", "Около пяти тысяч человек"),
    ("XIV век, т.е. давно", "четырнадцатый век, то есть давно"),
    ("   ", "   "),
    # R3: a date that names the day is nominative; set off or followed by the clause: genitive
    ("Сегодня 23 ноября 1999 г.",
     "Сегодня двадцать третье ноября тысяча девятьсот девяносто девятого года."),
    ("Наступило 1 января. Сегодня, 23 ноября, идёт дождь. Это было 5 мая.",
     "Наступило первое января. Сегодня, двадцать третьего ноября, идёт дождь."
     " Это было пятого мая."),
    # rn-tech.c (R27–R30)
    ("Python 3.10 и Ubuntu 26.04 с GNOME 50, дом No 7, 10 / 2.",
     "пайтон три точка десять и убунту двадцать шесть точка ноль четыре с гном пятьдесят,"
     " дом номер семь, десять делить на два."),
    ("См. стр. 5, данные ООН на https://a.ru/b.",
     "смотри страницу пять, данные о+он на эй, точка ру, слэш би."),
    # R35: acronyms as one word, stress on the end; initials
    ("Сотрудники ГИБДД и МВД, в ТиНАО.", "Сотрудники гибэдэд+э и эмвэд+э, в тина+о."),
    ("Ю. Гагарин полетел. Роман написал Гашек Я.",
     "ю — Гагарин полетел. Роман написал Гашек, йа."),
    ("Цена 2.50 доллара, сумма 5 рублей, от потери 100 долларов.",
     "Цена два доллара пятьдесят центов, сумма пять рублей, от потери ста долларов."),
    # the user's stress marks survive, in their form (user-stress.c)
    ("В 2024 г. за\u0301мок построили",
     "В две тысячи двадцать четвёртом году за\u0301мок построили"),
    ("Ок. 5 тыс. зам+ков", "Около пяти тысяч зам+ков"),
    ("21 кни\u0301га", "двадцать одна кни\u0301га"),
    ("XIV ве\u0301к", "четырнадцатый ве\u0301к"),
    ("ЗА\u0301МОК 5 руб.", "За\u0301мок пять рублей."),   # rn's case, the mark kept
    ("к 5 дома\u0301м", "к пяти дома\u0301м"),
    # R45: old and new style dates; the URL after another normalizer is checked below
    ("21 декабря (8 января) 1401 он умер.",
     "двадцать первого декабря (восьмого января) тысяча четыреста первого года он умер."),
    # R3: a line that is only a date names it
    ("21 декабря 1401", "двадцать первое декабря тысяча четыреста первого года"),
    ("Он умер 21 декабря.", "Он умер двадцать первого декабря."),
    # R46: known words read, unknown ones spelled
    ("Сайт qwzkit.com тут", "Сайт кью, дабл ю, зэд, кей, ай, ти, точка ком, тут"),
    ("Пиши на gmail.com или hotmail.com", "Пиши на джим+ейл, точка ком, или хотм+ейл, точка ком"),
    # R48: surnames in Latin letters; R49: -ing
    ("Ivanov, Petrov и Dostoevsky, а не whisky.", "Иванов, Петров и Достоевский, а не виски."),
    ("Это meeting.", "Это митинг."),
    # R50: CamelCase part by part
    ("Движок RUAccent и Silero.", "Движок ар ю эксэнт и сил+еро."),
    ("PulseAudio, DeepSeek и OpenAI.", "пэлс адиоу, дип сик и оупэн эй ай."),
    ("2+она", "два +она"),    # a sum, not a mark (rn reads no "+")
    # R54: the letters of vitamins and hepatitis by name; Cyrillic "С" is C
    ("В лимоне есть витамин С. Он полезен.", "В лимоне есть витамин цэ. Он полезен."),
    ("Витамины А, В, С, Е и РР.", "Витамины а, бэ, цэ, е и пэп+э."),
    ("Витамины A, B, C и E.", "Витамины а, бэ, цэ и е."),
    ("витамины группы В: В1, В6 и B12", "витамины группы бэ: бэ один, бэ шесть и бэ двенадцать"),
    ('витамин "с" и витамин «D»', 'витамин "цэ" и витамин "дэ"'),
    ("вит. D3+K2", "витамин дэ три плюс ка два"),
    ("гепатит В и гепатит С", "гепатит бэ и гепатит цэ"),
    ("Это С-витамин.", "Это цэ-витамин."),
    ("Витамин с кальцием.", "Витамин с кальцием."),
    ("Витамины: В холода пейте чай.", "Витамины: В холода пейте чай."),
    ("Нужны витамины РР и Н, а также К.", "Нужны витамины пэп+э и аш, а также ка."),
    ("Витамины: А — для зрения, С — для иммунитета.",
     "Витамины: а — для зрения, цэ — для иммунитета."),
    ("Пейте витамин С 500 мг.", "Пейте витамин цэ пятьсот миллиграммов."),
    ("Витамины в продуктах и витамины а также минералы.",
     "Витамины в продуктах и витамины а также минералы."),
    # R35: two initials before the surname; "Дж."
    ("Подписано В. И. Лениным.", "Подписано вэ +и — Лениным."),
    ("Это Дж. Р. Р. Толкин.", "Это джэ эр эр — Толкин."),
    # R51, R53, R55-R57: recorded reading errors (round brackets, initials, abbreviations)
    ("В Чебоксарах жил Ш. Иванов, а дом на Минском ш. стоит.",
     "В Чебоксарах жил шэ — Иванов, а дом на Минском шоссе стоит."),
    ("Стихи А.С.Пушкина и адмирала Ф.Ф.Ушакова.",
     "Стихи +а эс — Пушкина и адмирала эф эф — Ушакова."),
    ("Он жил (1906—1968) в Москве, дом (318) снесён.",
     "Он жил (тысяча девятьсот шестой — тысяча девятьсот шестьдесят восьмой) в "
     "Москве, дом (триста восемнадцать) снесён."),
    ("Король Карл III, Владимира III степени, XII фестиваля.",
     "Король Карл третий, Владимира третьей степени, двенадцатого фестиваля."),
    ("Весит 500 г. Массой 60 г.",
     "Весит пятьсот граммов. Массой шестьдесят граммов."),
    ("ул. Коцюбинского, 6А; корп. 2В.",
     "улица Коцюбинского, шесть а; корпус два вэ."),
    ("2009 – 10-е место, Сезоны 1904/05.",
     "две тысячи девятый — десятое место, Сезоны тысяча девятьсот четвёртый — пятый."),
    ("Время 1.48,51, счёт 45:23, масштаб 1:5.",
     "Время одна минута сорок восемь и пятьдесят одна, счёт сорок пять — двадцать "
     "три, масштаб один к пяти."),
    ("ISBN 978-5-02-036254-8 и [8] ссылка.",
     "ай эс би эн девятьсот семьдесят восемь, пять, ноль два, ноль тридцать шесть "
     "двести пятьдесят четыре, восемь и ссылка."),
    ("Вышли 11 т., 12 кн. и 29 т.",
     "Вышли одиннадцать томов, двенадцать книг и двадцать девять томов."),
    ("Треки 1-21 изданы 6 апреля 2018 - 1 серия.",
     "Треки с первого по двадцать первый изданы шестого апреля две тысячи "
     "восемнадцатого года — первая серия."),
    ("На 1st месте, August 1, 2017.",
     "На первом месте, огэст фэрст, твэнти сэвэнтин."),
    ("Асагири (яп. 朝霧 彩) — героиня.",
     "Асагири — героиня."),
    ("Масса велика. В 903 г. всё изменилось.",
     "Масса велика. В девятьсот третьем году всё изменилось."),
    ("2019. — P. 32. — 48 p.", "Две тысячи девятнадцатый. — страница тридцать два. — сорок восемь страниц."),
    ("СНиП и СанПиН 2.1.4.", "снип и санпин два один четыре."),
    ("Изд., испр. и доп.", "Издание, исправленное и дополненное."),
]

rnd = random.Random(1)
GARBAGE = [
    "1." * 8000,
    "а" * 8000,
    "9" * 16000,
    " ".join("%d.%d.%d" % (rnd.randrange(40), rnd.randrange(14), rnd.randrange(3000))
             for _ in range(1500)),
    "".join(chr(rnd.choice([rnd.randrange(0x20, 0x7f), rnd.randrange(0x400, 0x460),
                            rnd.randrange(0x2000, 0x2070), rnd.randrange(0x1f300, 0x1f600)]))
            for _ in range(5000)),
    "http://" + "a." * 3000 + "ru/" + "x/" * 2000,
    "Hello WORLD it's a TEST, ok? " * 500,
    "т.е. т.к. и т.д. и т.п. г. ул. д. кв. руб. коп. " * 180,
    "\u0301\u0300" * 4000 + "5",
    "XIV MMXXIV IVX " * 900,
    "5 кг/м² 10 °C 3,14 −7 ½ № 5 § 3 " * 350,
]


def run(lines, *opts):
    inp = "".join(l.replace("\n", " ") + "\n" for l in lines)
    r = subprocess.run([TEST, *opts], input=inp.encode(), capture_output=True, timeout=120)
    out = r.stdout.decode().split("\n")[:-1]
    if r.returncode != 0 or len(out) != len(lines):
        sys.exit("FAIL: exit %d, %d lines for %d\n%s" % (r.returncode, len(out), len(lines),
                                                         r.stderr.decode()[-2000:]))
    return [tuple(o.split("\t", 1)) for o in out], r.stderr.decode()


fail = 0
got, _ = run([k for k, _ in KNOWN], "--data", DATA)
for (inp, want), (_, out) in zip(KNOWN, got):
    if out != want:
        print("FAIL: %r\n want %r\n got  %r" % (inp, want, out))
        fail = 1

got, err = run(GARBAGE, "--data", DATA)
for inp, (ms, out) in zip(GARBAGE, got):
    assert len(inp.encode()) <= 16384, "longer texts pass through"
    print("%6s ms  %5d -> %5d bytes  %r" % (ms, len(inp.encode()), len(out.encode()), inp[:30]))
    if int(ms) > 5000:
        print("FAIL: too slow")
        fail = 1
    if not out.strip():
        print("FAIL: lost the text")
        fail = 1
if err:
    print(err[-2000:])

# no data: the python engine (here a missing helper), the text unchanged
got, err = run(["5 кг"], "--data", "/nonexistent", "--helper", "/nonexistent")
if got[0][1] != "5 кг" or "no rn data" not in err:
    print("FAIL: no data: %r %r" % (got, err))
    fail = 1
# --engine python never touches rn
got, err = run(["5 кг"], "--engine", "python", "--data", DATA, "--helper", "/nonexistent")
if got[0][1] != "5 кг" or "rn" in err.split(":")[0:2]:
    print("FAIL: engine python: %r %r" % (got, err))
    fail = 1
# the common Latin stage: after another normalizer (here "cat", which changes
# nothing) rn's latinization reads the Latin words and leaves the rest
LATIN = ["Я установил Linux и запустил Firefox, это 5 кг.", "Без латиницы: 5 кг, зам+ок."]
got, err = run(LATIN, "--engine", "command", "--command", "cat", "--data", DATA)
out = [o for _, o in got]
if any(c.isascii() and c.isalpha() for c in out[0]) or "5 кг" not in out[0] or out[1] != LATIN[1]:
    print("FAIL: latin stage: %r %r" % (out, err[-500:]))
    fail = 1
url, _ = run(["См. https://example.com/Download тут"], "--engine", "command", "--command", "cat",
             "--data", DATA)
if "://" in url[0][1] or any(c.isascii() and c.isalpha() for c in url[0][1]):
    print("FAIL: url in the latin stage: %r" % (url,))
    fail = 1
got, err = run(LATIN, "--engine", "command", "--command", "cat", "--data", DATA, "--latin", "no")
if [o for _, o in got] != LATIN:
    print("FAIL: --latin no: %r" % (got,))
    fail = 1
got, err = run(LATIN, "--engine", "command", "--command", "cat", "--data", "/nonexistent")
if [o for _, o in got] != LATIN:
    print("FAIL: latin stage without data: %r" % (got,))
    fail = 1
sys.exit(fail)
