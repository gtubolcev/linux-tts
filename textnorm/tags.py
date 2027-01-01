#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Topics of our fixes in the rn normalizer.

Every fix carries its topics as "#tag #tag" in a comment: at the end of a rule table entry,
inside the comment of an RN_FIX_* flag (rn/rn-num.h), after an N2W_FIX_* flag
(num2words/n2w-ru.h).

  tags.py               write RULES-BY-TOPIC.md
  tags.py --check       fail if a fix has no topic or an unknown one (meson test)
  tags.py chem          the fixes of one topic, with file and line
"""
import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent

TOPICS = {
    'date': 'Даты и месяцы',
    'year': 'Годы',
    'century': 'Века и тысячелетия',
    'time': 'Время: часы, минуты, спортивные результаты, часовые пояса',
    'range': 'Диапазоны',
    'case': 'Падеж, род и число по контексту',
    'ordinal': 'Порядковые числительные',
    'roman': 'Римские числа',
    'fraction': 'Дроби, проценты, отношения, десятичные',
    'number': 'Числа: большие, с нулями, группы разрядов',
    'money': 'Деньги',
    'unit': 'Единицы измерения',
    'abbr': 'Раскрытие сокращений',
    'acronym': 'Аббревиатуры: по буквам или словом',
    'name': 'Имена, инициалы, правители',
    'address': 'Адреса, дома, дороги',
    'geo': 'География: координаты, расстояния, страны',
    'ref': 'Ссылки и библиография: издания, страницы, тома, сноски',
    'chem': 'Химия, фармакология, медицина',
    'formula': 'Химические формулы и ионы',
    'science': 'Физика, астрономия, математика, биология',
    'sport': 'Спорт',
    'military': 'Военное дело',
    'tech': 'Компьютеры: адреса в сети, код, файлы',
    'code': 'Обозначения и шифры: модели техники, буквенно-цифровые коды',
    'latin': 'Латиница и английский',
    'symbol': 'Знаки и символы',
    'supsub': 'Символы в верхнем и нижнем регистрах: степени, индексы, сноски',
    'batch': 'Пакетные правки (темы смотрите по строкам таблиц)',
}

COMMENT_TAGS = re.compile(r'/\* ((?:#[a-z]+ ?)+)\*/')
TABLE = re.compile(r'\b(CASE_RULES|HOUSE|\w*RULES\d*|YEARS\d+)\[\][^;=]*=\s*\{\s*$')
ENTRY = re.compile(r'\t(\{|T\(|"|[A-Z_0-9]+ ")')


def read(name):
    return (ROOT / name).read_text(encoding='utf-8')


def entries():
    """(file, table, index, first line, source text, tags) of every rule table entry"""
    for path in sorted((ROOT / 'rn').glob('rn-fixes*.[ch]')):
        lines = path.read_text(encoding='utf-8').split('\n')
        for start, line in enumerate(lines):
            m = TABLE.search(line)
            if not m:
                continue
            end = next(k for k in range(start, len(lines)) if lines[k].startswith('};'))
            first = [k for k in range(start + 1, end)
                     if ENTRY.match(lines[k]) and not lines[k - 1].rstrip().endswith('\\')]
            for n, k in enumerate(first):
                stop = first[n + 1] if n + 1 < len(first) else end
                code, tags, comment = [], [], False
                for s in (x.strip() for x in lines[k:stop]):
                    if comment or s.startswith('/*'):
                        comment = '*/' not in s
                        continue
                    if s.startswith('#'):
                        continue
                    for found in COMMENT_TAGS.findall(s):
                        tags += re.findall(r'[a-z]+', found)
                    code.append(COMMENT_TAGS.sub('', s).rstrip())
                yield (f'rn/{path.name}', m[1], n, k + 1, ' '.join(code), tags)


def key(source):
    return hashlib.sha1(source.encode()).hexdigest()[:10]


def numbered():
    """{rule: (tags, description)} of the numbered rules of QUIRKS.md"""
    rules, header = {}, read('rn/rn-num.h')
    for flag in re.finditer(r'#define RN_FIX_\w+ 0x\w+\s*/\*(.*?)\*/', header, re.S):
        text = re.sub(r'\s*\n\s*\*\s*', ' ', flag[1]).strip()
        number = re.search(r'\bR\d+\b', text)[0]
        tags = re.findall(r'(?<!\S)#([a-z]+)', text)
        text = re.sub(r'(?<!\S)#[a-z]+|\b' + number + r'\b,?', '', text).strip()
        rules[number] = (tags, text)
    block = re.search(r'Topics of the rules without a flag.*?\*/', header, re.S)[0]
    for number, tags in re.findall(r'\b(R\d+)\s+((?:#[a-z]+ ?)+)', block):
        rules[number] = (re.findall(r'[a-z]+', tags), '')
    n2w = re.findall(r'#define N2W_FIX_\w+ (\d+)u[ \t]*/\*(.*?)\*/', read('num2words/n2w-ru.h'))
    for bit, tags in n2w:
        rules[f'N{int(bit).bit_length()}'] = (re.findall(r'#([a-z]+)', tags), '')
    for row in read('QUIRKS.md').split('\n'):
        cells = [c.strip() for c in row.split(' | ')]
        number = cells[0].lstrip('| ')
        if number in rules:
            # R37: without the note about where the rule was found
            rules[number] = (rules[number][0], re.sub(r'^Oracle .*?\): ', '', cells[1]))
    return rules


def check():
    errors = []
    for name, table, n, line, _, tags in entries():
        if not tags:
            errors.append(f'{name}:{line}: {table}[{n}] has no topic, add /* #tag */')
        errors += [f'{name}:{line}: unknown topic #{t}' for t in tags if t not in TOPICS]
    rules = numbered()
    for number, (tags, _) in rules.items():
        if not tags:
            errors.append(f'{number}: no topic')
        errors += [f'{number}: unknown topic #{t}' for t in tags if t not in TOPICS]
    flags = len(re.findall(r'#define RN_FIX_', read('rn/rn-num.h')))
    if flags > len(rules):
        errors.append('an RN_FIX_ flag without its R number and topics in the comment')
    for row in read('QUIRKS.md').split('\n'):
        m = re.match(r'\| (R\d+) \|.*\| fixed[^|]*\|\s*$', row)
        if m and m[1] not in rules:
            errors.append(f'{m[1]} (QUIRKS.md): no topic, see the block in rn/rn-num.h')
    return errors


def examples():
    out = {}
    path = ROOT / 'rule-examples.tsv'
    for row in path.read_text(encoding='utf-8').split('\n'):
        if row and not row.startswith('#'):
            k, before, after = row.split('\t')
            out[k] = (before, after)
    return out


def code_span(text):
    fence = '``' if '`' in text else '`'
    return f'{fence} {text} {fence}' if fence == '``' else f'`{text}`'


def report():
    rules, known = numbered(), examples()
    table = list(entries())

    def order(number):
        return (number[0] != 'N', int(number[1:]))

    out = ['# Правки нормализатора по темам', '',
           'Этот файл создаёт `textnorm/tags.py` из меток `#тема` в комментариях кода —',
           'руками его не править. Одна правка может входить в несколько тем.', '',
           '- все правки темы с файлом и строкой: `python3 textnorm/tags.py chem`;',
           '- то же через grep: `grep -rn "#chem" textnorm/rn`;',
           '- R… и N… — номера из [QUIRKS.md](QUIRKS.md), остальное — строки таблиц правил;',
           '- примеры «было → стало» из `rule-examples.tsv` — это полный выход нормализатора',
           '  на коротком куске текста, где срабатывает именно эта строка.', '',
           '| Тема | Метка | Номерные | Строк таблиц |', '|---|---|---|---|']
    groups = {}
    for tag, title in TOPICS.items():
        a = sorted((n for n, (t, _) in rules.items() if tag in t), key=order)
        b = [e for e in table if tag in e[5]]
        groups[tag] = (a, b)
        out.append(f'| {title} | `#{tag}` | {len(a)} | {len(b)} |')
    for tag, title in TOPICS.items():
        a, b = groups[tag]
        out += ['', f'## {title} (`#{tag}`)', '']
        for number in a:
            tags, text = rules[number]
            text = text if len(text) <= 160 else text[:157].rsplit(' ', 1)[0] + ' …'
            also = ' '.join('#' + t for t in tags if t != tag)
            out.append(f'- **{number}** {text}' + (f' _({also})_' if also else ''))
        if a and b:
            out.append('')
        bare = 0
        for *_, source, tags in b:
            if key(source) in known:
                before, after = known[key(source)]
                also = ' '.join('#' + t for t in tags if t != tag)
                out.append(f'- {code_span(before)} → {code_span(after)}'
                           + (f' _({also})_' if also else ''))
            else:
                bare += 1
        if bare:
            out.append(f'- строк без примера: {bare} — `python3 textnorm/tags.py {tag}`')
    (ROOT / 'RULES-BY-TOPIC.md').write_text('\n'.join(out) + '\n', encoding='utf-8')


def show(tag):
    for number, (tags, text) in numbered().items():
        if tag in tags:
            print(f'{number}: {text}')
    for name, table, n, line, source, tags in entries():
        if tag in tags:
            print(f'textnorm/{name}:{line}: {source[:110]}')


def main():
    arg = sys.argv[1] if len(sys.argv) > 1 else None
    if arg == '--check':
        errors = check()
        print('\n'.join(errors) if errors else 'every fix has a topic')
        return bool(errors)
    if arg:
        show(arg.lstrip('#'))
    else:
        report()
    return 0


if __name__ == '__main__':
    sys.exit(main())
