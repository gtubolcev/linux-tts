# linux-tts

[English](README.md) | **Русский**

**Синтез речи общего назначения для Linux, с упором на низкую ресурсоёмкость.** Голоса
работают локально, на процессоре или видеокарте; текст никуда не отправляется.

Проект подключается к [speech-dispatcher](https://github.com/brailcom/speechd), поэтому
работает с Orca, Firefox, `spd-say` и другими программами, которые говорят через
speech-dispatcher.

Сейчас проект тестируется на русском и частично на английском. Добавление и тестирование
английского, немецкого и других языков будут в ближайшее время.

Модули построены на общем каркасе. Для каждого голоса задан профиль: какие этапы обработки
текста ему нужны и в каком виде он принимает ударения. Этапы общие для всех:

- **Нормализация** (числа, даты, сокращения). Для русского по умолчанию — собственный порт
  [ru-normalizr](https://github.com/NickZaitsev/ru-normalizr) на C с доработками; на выбор
  также оригинальный ru-normalizr, ru-tn-prolog, normnorm или своя команда. Для других
  языков — [zyphra-textnorm](https://github.com/Zyphra/zyphra-textnorm).
- **Ударения и ё** по словарям.
- **Омографы** разбирает Silero Stress; запасные варианты — RUAccent и правила.
- **Латиница** в русском тексте записывается русскими буквами (запланировано).

Основные голоса работают на [audio.cpp](https://github.com/0xShug0/audio.cpp) (GGML,
процессор или Vulkan).

Часть движков и голосов ставится пакетами, остальные скачивает загрузчик из приложения
настроек. Движки и голоса с несвободными лицензиями в пакеты не входят: вы устанавливаете
их сами.

Вместе с этим:

- графическое приложение
  [xfce4-speech-settings](https://github.com/gtubolcev/xfce4-speech-settings) (GTK3, работает
  и вне Xfce) для выбора голоса, настройки обработки текста и загрузки голосов;
- расширение для браузера, читающее веб-страницы вслух, в духе Read Aloud (в разработке);
- интерфейс командной строки и интерфейс для текстового терминала (в планах).

## Модули

Основной модуль — `sd_audiocpp` (`audiocpp/`) на
[audio.cpp](https://github.com/0xShug0/audio.cpp) (ggml; процессор или Vulkan). Его голоса:

| Голоса | Языки | Лицензия модели |
|---|---|---|
| [Supertonic 3](https://huggingface.co/Supertone/supertonic-3) | ru в нашем каталоге | OpenRAIL-M |
| [Piper](https://github.com/OHF-Voice/piper1-gpl) | в пакетах ru, en, de, fr, es, it, pl, kk; остальные в приложении настроек | у каждого голоса своя |
| [Pocket TTS](https://huggingface.co/kyutai/pocket-tts) | en, fr, de, it, es, pt | CC BY 4.0 |
| [Shtorm](https://huggingface.co/ArtShtorm/Shtorm-PocketTTS-RU) (Pocket TTS), 206 голосов | ru | CC BY 4.0 |
| [tiny-voca-ru](https://huggingface.co/egnch/tiny-voca-ru) | ru | Apache-2.0 |
| [Kokoro-82M](https://huggingface.co/hexgrad/Kokoro-82M) | en, es, fr, hi, it, pt | Apache-2.0 |
| [Kokoro-ru](https://huggingface.co/zaakirio/kokoro-ru) | ru | OpenRAIL |
| [TeraTTS v2](https://huggingface.co/TeraSpace/TeraTTSv2) | ru, en | OpenRAIL-M |
| [Silero TTS v5_6](https://github.com/snakers4/silero-models) | ru | CC BY-NC-SA 4.0 (некоммерческая; скачивает пользователь) |

Прежние модули на ONNX Runtime (`sd_sherpa-onnx` и другие) сняты: их голоса работают на
audio.cpp, исходники сохранены в `onnx-modules/`.

В PPA также есть RHVoice и espeak-ng (`linux-tts-espeak`) с нашими исправлениями и
speech-dispatcher с исправлениями перезагрузки настроек (они приняты в основной проект, но
ещё не вышли в релизе). В `extra/` лежат модули, не собираемые в пакеты (`zonos3`).

Как связаны модули, библиотеки и железо: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
Рецепты сопутствующих пакетов: [packaging/README.md](packaging/README.md).

## Обработка текста

Перед тем как голос прочтёт текст, модули проводят его через одни и те же этапы:

1. **Нормализация.** Числа, даты, единицы измерения и сокращения превращаются в слова.
   Русский текст обрабатывает `textnorm/rn` — порт
   [ru-normalizr](https://github.com/NickZaitsev/ru-normalizr) на C с исправленными
   странностями оригинала (`textnorm/QUIRKS.md`); `TextNormalizationEngine` выбирает
   другой: `ru_normalizr`, `ru_tn_prolog`, `normnorm`, `command`. Другие языки идут в
   [zyphra-textnorm](https://github.com/Zyphra/zyphra-textnorm). `TextNormalization no` в
   `.conf` модуля отключает этап.
   **Латинские слова в русском тексте** (`TextNormalizationLatin`, включено по умолчанию;
   работает и после других русских нормализаторов) записываются русскими буквами:
   - названия и термины из нашей небольшой таблицы («Linux» → «линукс», «Xiaomi» →
     «сяоми»);
   - английские слова — по произношению из CMUdict; слова, которых там нет, — как их читает
     `espeak-ng`, а без него по правилам чтения;
   - русские фамилии — буква за буквой («Ivanov» → «иванов»);
   - в адресах сайтов и почты известное слово читается, остальное диктуется по буквам, а
     точка читается как «точка».
   DOI объявляется как «ди о ай» без длинного номера; с `TextNormalizationReadDOI yes`
   читается и номер.

   Пока не умеет: английские омографы («read», «wind») читаются одним способом, а названия
   в CamelCase читаются плохо.
2. **Ударения и ё** (`TextStress`, включено по умолчанию). Русские словари ударений,
   омографы разбирает Silero Stress, запасные варианты — RUAccent и правила. Вид отметки
   зависит от голоса (U+0301, «+» или только ё); Kokoro и TeraTTS ставят ударения
   сами.
3. **Переписывание по произношению и фонемы** — для движков, которым это нужно.

Эти этапы доступны и как внутренняя библиотека `liblinux-tts-text.so.0` (пакет
`linux-tts-text`), её загружает `sd_rhvoice` из PPA.

## Установка

Ubuntu 24.04 и 26.04:

    sudo add-apt-repository ppa:gtubolcev/linux-tts
    sudo apt install xfce4-speech-settings linux-tts-ru     # или linux-tts-en

Для Debian 13 (файлы `.deb`) и Arch Linux (пакеты) всё приложено к каждому
[релизу на GitHub](https://github.com/gtubolcev/linux-tts/releases). Дальше выберите
синтезатор и скачайте голоса в приложении настроек. Проект на ранней стадии; что есть в
PPA, описано в [packaging/README.md](packaging/README.md).

## Сборка

В каждом каталоге есть `build.sh` (в docker) и `build-deb.sh`; модели собираются в пакеты
отдельно.

## Лицензия

GPL-3.0-or-later, см. [LICENSE](LICENSE) (до 2026-11-20 код был под MIT).
`onnx-modules/vosk/vosk.c` — порт Python-пакета `vosk_tts`, а `kokoro/ru-g2p.c` — порт `ru_g2p.py` из
kokoro-ru, оба под Apache-2.0. У моделей свои лицензии (OpenRAIL-M, Apache-2.0, CC-BY-4.0,
CC-BY-NC-4.0 …), см. пакеты моделей. Модели Silero и silero-tts-onnx распространяются под
CC BY-NC-SA 4.0 и в наши пакеты не входят.
