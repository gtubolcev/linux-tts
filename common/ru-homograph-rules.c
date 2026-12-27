/*
 * ru-homograph-rules - context rules for Russian homographs (see
 * ru-homograph-rules.h)
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ru-homograph-rules.h"

#include <string.h>

#define RULES_ERROR (g_quark_from_static_string ("ru-homograph-rules"))
#define NEAR 4                  /* words away, same clause */
#define FAR 6                   /* words away, any clause, when NEAR finds nothing */

/* The table.  Each line:
 *
 *   forms | sense: triggers | sense: triggers ...
 *
 * forms: the words (lower case, е for ё) the line is for.
 * sense: the start of the stressed form, through the "+" or a letter more
 *   ("р+у" = ру́ки, "рук+" = руки́); the rest of the word follows unchanged.
 * triggers, one of them is enough:
 *   word, stem*   a word (or a word starting so) up to 4 words away in the
 *                 same clause, or else up to 6 words away
 *   <t, >t        t is the word right before / after, no punctuation between
 *   t may be a class: @gen @acc (prepositions with genitive / accusative),
 *   @pl (plural modifier: мои, эти, новые), @fem (feminine oblique singular
 *   modifier: моей, этой, новой), @mgen (masculine/neuter genitive: моего,
 *   нового), @loc (masculine/neuter prepositional: этом, пятом), @num
 *   (digits), @inf (an infinitive).
 *   &t            a word as above, ignored if any "!t" word of the sense is
 *                 up to 6 words away
 * Two senses triggered: no decision, the model decides.
 *
 * After два, две, обе, три and the like (adjectives may stand between) a
 * noun has the form of the genitive singular: "две большие стены" is стен+ы.
 * A plural predicate gives the sense with <@pl (nominative plural): "были"
 * right before the noun (adjectives may stand between), or the noun starting
 * the clause and the predicate after it ("стены разрушены", "реки текут").
 *
 * Above all other rules:
 *   <@count     right after два, три, четыре: the counting form (два шага́,
 *               ряда́, следа́, шара́);
 *   <@countadj  the same with adjectives between (два долгих часа́; for the
 *               other nouns it is "два широких ша́га");
 *   >@approx    the approximate order (часа́ два);
 *   <@nil       ни следа́, ни одного следа́, и следа́ не осталось;
 *   <@none      ни одного шара́;
 *   @price      дешевле, дороже or a sum of money in the clause (сто́ит).
 *
 * @same on a line: "этот", "тот" before a word that stood earlier in the text
 * takes the reading of that one ("на горе стоит замок, этот замок ...").
 *
 * The sense with both <@gen and <@fem (feminine) or <@mgen (masculine,
 * neuter) is taken then, whatever else is triggered.
 *
 * Every sense must give a variant of omographs.json.gz:
 * ru-homograph-test --check-rules checks it. */
static const gchar *const builtin[] = {

  /* nouns: genitive singular vs nominative/accusative plural */
  /* feminine, the genitive stressed at the end */
  "руки | рук+: <@fem <@gen | р+у: <@pl <@acc",
  "ноги | ног+: <@fem <@gen | н+о: <@pl <@acc",
  "реки | рек+: <@fem <@gen | р+е: <@pl <@acc",
  /* gland: "предстательной железы" / "щитовидные железы" */
  "железы | желез+: <@fem <@gen <рак <аденома <опухоль <гиперплазия <воспаление <функция | ж+е: <@pl <@acc",
  "стены | стен+: <@fem <@gen | ст+е: <@pl <@acc",
  "воды | вод+: <@fem <@gen <наличие <наличия <наличии <отсутствие <отсутствия <отсутствии <количество <объем <уровень <запасы <качество <температура <нехватка | в+о: <@pl <@acc",
  "горы | гор+: <@fem <@gen | г+о: <@pl <@acc",
  "головы | голов+: <@fem <@gen | г+о: <@pl <@acc",
  "главы | глав+: <@fem <@gen | гл+а: <@pl <@acc",
  "стороны | сторон+: <@fem <@gen | ст+о: <@pl <@acc",
  "земли | земл+: <@fem <@gen | з+е: <@pl <@acc",
  "страны | стран+: <@fem <@gen | стр+а: <@pl <@acc",
  "спины | спин+: <@fem <@gen | сп+и: <@pl <@acc",
  "души | душ+: <@fem <@gen | д+у: <@pl <@acc",
  "цены | цен+: <@fem <@gen | ц+е: <@pl <@acc",
  "среды | сред+: <@fem <@gen | ср+е: <@pl <@acc",
  "строки | строк+: <@fem <@gen | стр+о: <@pl <@acc",
  "игры | игр+: <@fem <@gen | +и: <@pl <@acc",
  "волны | волн+: <@fem <@gen | в+о: <@pl <@acc",
  "войны | войн+: <@fem <@gen | в+о: <@pl <@acc",
  "зимы | зим+: <@fem <@gen | з+и: <@pl <@acc",
  "доски | доск+: <@fem <@gen | д+о: <@pl <@acc",
  "глубины | глубин+: <@fem <@gen | глуб+и: <@pl <@acc",
  "высоты | высот+: <@fem <@gen | выс+о: <@pl <@acc",
  "величины | величин+: <@fem <@gen | велич+и: <@pl <@acc",
  "длины | длин+: <@fem <@gen | дл+и: <@pl <@acc",
  "частоты | частот+: <@fem <@gen | част+о: <@pl <@acc",
  "чистоты | чистот+: <@fem <@gen | чист+о: <@pl <@acc",
  "семьи | семь+: <@fem <@gen | с+е: <@pl <@acc",
  "трубы | труб+: <@fem <@gen | тр+у: <@pl <@acc",
  "дыры | дыр+: <@fem <@gen | д+ы: <@pl <@acc",
  "норы | нор+: <@fem <@gen | н+о: <@pl <@acc",
  "козы | коз+: <@fem <@gen | к+о: <@pl <@acc",
  "свечи | свеч+: <@fem <@gen | св+е: <@pl <@acc",
  "змеи | зме+: <@fem <@gen | зм+е: <@pl <@acc",
  /* neuter, the genitive stressed at the end */
  "окна | окн+: <@mgen <@gen | +о: <@pl <@acc",
  "числа | числ+: <@mgen <@gen | ч+и: <@pl <@acc",
  "письма | письм+: <@mgen <@gen | п+и: <@pl <@acc",
  "вина | вин+: <@mgen <@gen | в+и: <@pl <@acc",
  "лица | лиц+: <@mgen <@gen | л+и: <@pl <@acc",
  "кольца | кольц+: <@mgen <@gen | к+о: <@pl <@acc",
  "яйца | яйц+: <@mgen <@gen | +я: <@pl <@acc",
  "ядра | ядр+: <@mgen <@gen | +я: <@pl <@acc",
  "пятна | пятн+: <@mgen <@gen | п+я: <@pl <@acc",
  "утра | утр+: <@mgen <@gen | +у: <@pl",
  /* masculine and neuter, the genitive stressed on the stem */
  "дома | д+о: <@mgen <@gen | дом+: <@pl <@acc",
  "голоса | г+о: <@mgen <@gen | голос+: <@pl <@acc",
  "слова | сл+о: <@mgen <@gen | слов+: <@pl <@acc",
  "глаза | гл+а: <@mgen <@gen | глаз+: <@pl <@acc",
  "места | м+е: <@mgen <@gen | мест+: <@pl <@acc",
  "цвета | цв+е: <@mgen <@gen | цвет+: <@pl <@acc",
  "дела | д+е: <@mgen <@gen | дел+: <@pl <@acc",
  "тела | т+е: <@mgen <@gen | тел+: <@pl <@acc",
  "поля | п+о: <@mgen <@gen | пол+: <@pl <@acc",
  "моря | м+о: <@mgen <@gen | мор+: <@pl <@acc",
  "леса | л+е: <@mgen <@gen | лес+: <@pl <@acc",
  "берега | б+е: <@mgen <@gen | берег+: <@pl <@acc",
  "города | г+о: <@mgen <@gen | город+: <@pl <@acc",
  "века | в+е: <@mgen <@gen | век+: <@pl <@acc",
  "края | кр+а: <@mgen <@gen | кра+: <@pl <@acc",
  "острова | +о: <@mgen <@gen | остров+: <@pl <@acc",
  "облака | +о: <@mgen <@gen | облак+: <@pl <@acc",
  "вечера | в+е: <@mgen <@gen | вечер+: <@pl <@acc",
  "холода | х+о: <@mgen <@gen | холод+: <@pl <@acc",
  "номера | н+о: <@mgen <@gen | номер+: <@pl <@acc",
  "адреса | +а: <@mgen <@gen | адрес+: <@pl <@acc",
  "корпуса | к+о: <@mgen <@gen | корпус+: <@pl <@acc",
  "поезда | п+о: <@mgen <@gen | поезд+: <@pl <@acc",
  "паспорта | п+а: <@mgen <@gen | паспорт+: <@pl <@acc",
  "тома | т+о: <@mgen <@gen | том+: <@pl <@acc",
  "сорта | с+о: <@mgen <@gen | сорт+: <@pl <@acc",
  "рода | р+о: <@mgen <@gen | род+: <@pl <@acc",
  "рога | р+о: <@mgen <@gen | рог+: <@pl <@acc",
  "меха | м+е: <@mgen <@gen | мех+: <@pl <@acc",
  "снега | сн+е: <@mgen <@gen | снег+: <@pl <@acc",
  "луга | л+у: <@mgen <@gen | луг+: <@pl <@acc",
  "бока | б+о: <@mgen <@gen | бок+: <@pl <@acc",
  "веса | в+е: <@mgen <@gen | вес+: <@pl <@acc",
  "тона | т+о: <@mgen <@gen | тон+: <@pl <@acc",
  "права | пр+а: <@mgen <@gen | прав+: <@pl <@acc",
  "сердца | с+е: <@mgen <@gen | сердц+: <@pl <@acc",
  "зеркала | з+е: <@mgen <@gen | зеркал+: <@pl <@acc",
  "стада | ст+а: <@mgen <@gen | стад+: <@pl <@acc",
  /* animate: the accusative plural is the genitive form, so no @acc */
  "мастера | м+а: <@mgen <@gen | мастер+: <@pl",
  "директора | дир+е: <@mgen <@gen | директор+: <@pl",
  "доктора | д+о: <@mgen <@gen | доктор+: <@pl",
  "профессора | проф+е: <@mgen <@gen | профессор+: <@pl",

  /* "в этом году", "в 1725 году", "раз в году", but "к Новому году" */
  "году | год+: <в <во <@loc <же | г+о: <к <ко",
  /* the counting form after два, три, четыре (above the other rules) */
  "часа | час+: <@countadj >@approx | ч+а: <@gen <@mgen <более <менее <больше <меньше <свыше <четверть <течение <раньше <позже",
  "шага | шаг+: <@count >два >три >четыре | ш+а: <@gen <@mgen <более <менее <больше <меньше",
  "ряда | ряд+: <@count >два >три >четыре | р+я: <@gen <@mgen >причин >других >случаев >факторов >стран >лет",
  "следа | след+: <@count <@nil >два >три >четыре | сл+е: <@gen <@mgen",
  "шара | шар+: <@count <@none >два >три >четыре | ш+а: <@gen <@mgen",

  /* two words with one spelling */
  "замок | з+а: средневеков* старинн* рыцарск* королевск* феодальн* песочн* воздушн* готическ* древн* неприступн* башн* корол* граф* барон* принц* призрак* привидени* крепост* дворц* &стоит &стоял* &стоящ* !дорого !дороже !дешево !дешевле !недорого !немало !сколько !ли !руб !рубл* !доллар* !евро !копе* !денег !деньги !тысяч* !миллион* !цена !цену !@num !@inf !двер* !ворот* !калитк* !сара* !гараж* !сундук* !шкаф* !ящик* !чемодан* !сейф* | зам+о: висяч* навесн* дверн* врезн* кодов* амбарн* ключ* отмычк* скважин* щелкн* взлома* запер* заперт* отпер* зажиган* молни* ржав* заржав* <на <под @price @same",
  "замка замку замком замки замков замкам замками замках | з+а: средневеков* старинн* рыцарск* королевск* феодальн* песочн* воздушн* готическ* древн* неприступн* башн* корол* граф* барон* принц* призрак* привидени* крепост* дворц* | замк+: висяч* навесн* дверн* врезн* кодов* амбарн* ключ* отмычк* скважин* щелкн* взлома* запер* заперт* отпер* зажиган* молни* ржав* заржав* <на <под @same",
  "замке | з+а: средневеков* старинн* рыцарск* королевск* феодальн* песочн* воздушн* готическ* древн* неприступн* башн* корол* граф* барон* принц* призрак* привидени* крепост* дворц* <в | замк+: висяч* навесн* дверн* врезн* кодов* амбарн* ключ* отмычк* скважин* щелкн* взлома* запер* заперт* отпер* зажиган* молни* ржав* заржав* застрял* поверн* повора* <на <под @same",
  "мука муки муку мукой муке | мук+: пшеничн* ржан* кукурузн* рисов* гречнев* овсян* блин* тест* пирог* хлеб* испек* испеч* сорт* мешок мешк* сахар* яйц* масл* замес* просеи* просея* килограмм* грамм* стакан* ложк* щепотк* <из | м+у: адск* душевн* мучени* страдан* совест* творчеств* ревност* выбор* крестн* смертн* родов* нечеловеческ* невыносим* танталов*",
  "орган органа органов органе органом органам органами органах | +о: власт* государствен* исполнительн* законодательн* местн* самоуправлен* внутренн* пищеварен* дыхани* чувств* половы* донор* пересад* надзор* следствен* правоохранительн* управлен* контрол* здравоохранен* муниципальн* федеральн* региональн* судебн* организм* | орг+а: органист* бах* концерт* музык* клавиш* токкат* фуг* костел* собор* <на",
  /* "на органы" is no organ music */
  "органы | +о: власт* государствен* исполнительн* законодательн* местн* самоуправлен* внутренн* пищеварен* дыхани* чувств* половы* донор* пересад* надзор* следствен* правоохранительн* управлен* контрол* здравоохранен* муниципальн* федеральн* региональн* судебн* организм* прода* трансплант* изъят* пожертв* | орг+а: органист* бах* концерт* музык* клавиш* токкат* фуг* костел* собор*",
  "хлопок | хл+о: ткан* рубаш* рубах* натуральн* выращ* сбор* урожа* египетск* узбек* волокн* плантац* сорочк* футболк* джинс* шерст* шелк* синтетик* полиэстер* процент* | хлоп+о: громк* раздал* ладош* ладон* выстрел* оглушительн* резк*",
  "хлопка хлопку хлопком хлопке | хл+о: ткан* рубаш* рубах* натуральн* выращ* сбор* урожа* египетск* узбек* волокн* плантац* сорочк* футболк* джинс* шерст* шелк* синтетик* полиэстер* процент* | хлопк+: громк* раздал* ладош* ладон* выстрел* оглушительн* резк*",
  "духи духов духами | дух+: флакон* аромат* запах* пахл* пахн* французск* женск* мужск* туалетн* парфюм* брызну* надушил* | д+у: злы* зло* добры* предк* лесн* призрак* вызыва* умерш* шаман* нечист* демон* бесплотн*",
  "белки белкам | белк+: углевод* жир* яичн* аминокисл* синтез* ферм* молочн* растительн* рацион* питани* калори* мышц* >глаз | б+е: орех* дупл* прыга* рыж* хвост* шишк* бурундук* пушист* грызун* кормушк* белочк*",
  "белок | бел+: углевод* жир* яичн* аминокисл* синтез* ферм* молочн* растительн* рацион* питани* калори* мышц* | б+е: орех* дупл* бурундук* грызун*",
  "атлас атласа атласе | атл+: шелк* ткан* плать* лент* блестящ* | +а: географ* карт* анатомическ* звездн* автомобильн* >мира",
  "ирис ириса | ир+: конфет* сладк* тянуч* жева* сливочн* кондитер* фантик* | +и: цвет* цвел* сад* клумб* лепест* букет* луковиц* болотн* садов* корневищ*",
  "острота остроты остроту остротой | острот+: теря* потеря* утрат* прида* снизи* сниж* сгла* зрени* нож* лезви* перц* вкус* ощущен* проблем* конфликт* слух* >ума >момента >ситуации >боли блюд* соус* | остр+о: смешн* удачн* пошл* плоск* шутк* отпустил* отпуска* рассмеш* рассмея* остроумн* каламбур* анекдот*",
  "полки полкам полках | п+о: книжн* книг* кухонн* шкаф* магазин* стеклянн* вешал* повесил* расставил* стеллаж* пыль* | полк+: солдат* войск* арми* пехотн* кавалер* гвардейск* танков* стрелков* командир* наступа* фронт* дивизи* бригад* батальон* полковник* генерал*",
  "стрелки стрелкам | стр+е: часов* часы циферблат* компас* указыва* показыва* вправо влево перевод* минутн* секундн* | стрелк+: метк* снайпер* отряд* винтов* лучн* автоматчик* полка полк полку роты взвода батальона дивизии",
  "кружки кружкам | кр+у: чай* кофе* пив* налил* налить налью нальет* чашк* керамич* фарфор* эмалированн* кипят* | кружк+: рисовани* танц* шахмат* музыкальн* литературн* посеща* записа* школьн* спортивн* творческ* >по",
  "уже | +у: <гораздо <намного <чуть <немного <значительно <куда <несколько <вдвое <втрое >чем >прежнего >обычного",
  "плачу | плач+: >за >налог* >налоги >штраф* >деньги >наличными >по | пл+а: слез* навзрыд горько рыда* >от",
  "стоит стоят | ст+о: @price >ли >того >денег >рубл* >доллар* >евро >копе* >тысяч* >миллион* >дорого >дешево >недорого >немало >@num | сто+: >на >у >возле >около >перед >под >над >рядом >посреди >среди >вдоль >напротив >неподвижно",
  "дорогой | дор+о: <@fem | дорог+: <мой <твой <наш <ваш <свой <очень >друг >мой >подарок >товарищ",
  "целую | цел+: >тебя >вас >его >ее >их >крепко >нежно <крепко <нежно | ц+е: >ночь >неделю >вечность >жизнь >минуту >секунду >кучу >пачку >тарелку >пиццу >буханку >банку >бутылку >зиму",
  "сорока | сорок+: <@gen <более <менее <свыше <лет >лет >рублей >минут >человек >процентов >тысяч >градусов >километров >дней >@num | сор+о: белобок* трещ* стрекот* птиц* воровк*",
  "села | сел+: <@gen <@mgen жител* окраин* | с+е: >на >за <она",
  "засыпали | засып+: сон* спать кроват* постел* устал* | зас+ы: песк* земл* яму ям* щебн* снег* листв* вопрос* подарк* цветам*",
  "жаркое | жарк+: <на подал* говядин* свинин* баранин* горшоч* приготов* картош* | ж+а: >лето >солнце >время >утро >дыхание >пламя >лето",
  "видение | в+и: >мира >ситуации >проблемы <свое <собственное <особое <художественное <стратегическое <ясное <четкое | вид+е: явил* призрач* &ночн* страшн* чудн* !прибор* !режим* !функци* !камер* !очки",
  NULL
};

typedef struct
{
  gchar *sense;                 /* "рук+" */
  gchar **trig;
} Sense;

typedef struct
{
  Sense *senses;
  guint n;
} Line;

struct RuHomoRules
{
  GPtrArray *lines;             /* Line *, owned */
  GHashTable *forms;            /* form -> GPtrArray of Line * */
};

static const gchar *const gen_w[] = {
  "у", "из", "от", "до", "без", "для", "около", "возле", "мимо", "после", "кроме", "вокруг",
  "среди", "против", "вдоль", "ради", "из-за", "из-под", "напротив", "позади", "внутри", "вне",
  "с", "со", "ни", "нет", "посреди", "вместо", "близ", "вблизи", "подле", "помимо", NULL
};
static const gchar *const acc_w[] = {
  "в", "во", "на", "за", "про", "через", "сквозь", "под", "подо", NULL
};
static const gchar *const pl_w[] = {
  "мои", "твои", "свои", "наши", "ваши", "эти", "те", "все", "такие", "какие", NULL
};
static const gchar *const fem_w[] = {
  "моей", "твоей", "своей", "нашей", "вашей", "этой", "той", "одной", "всей", "самой", NULL
};
/* numerals that take the genitive singular */
static const gchar *const two_f[] = { "две", "обе", "три", "четыре", "полторы", NULL };
static const gchar *const two_m[] = { "два", "оба", "три", "четыре", "полтора", NULL };
/* -ой words that are no feminine modifiers */
static const gchar *const fem_stop[] = {
  "мой", "твой", "свой", "домой", "порой", "собой", "тобой", "мной", "ей", "ней", "чей", "сей",
  "зимой", "весной", "открой", "закрой", "прикрой", "накрой", "покрой", "укрой", "раскрой",
  "построй", "настрой", "устрой", "строй", "успокой", "спой", "пой", "вырой", "зарой", "рой", NULL
};
/* -мой words that are */
static const gchar *const fem_ok[] = { "прямой", "немой", "самой", NULL };
static const gchar *const mgen_stop[] = {
  "его", "него", "много", "немного", "долго", "строго", "дорого", "убого", "полого", "ничего",
  "никого", "чего", "кого", NULL
};

static gboolean
in (const gchar *const *list, const gchar *w)
{
  return g_strv_contains (list, w);
}

static gboolean
ends (const gchar *w, const gchar *suffix)
{
  return g_str_has_suffix (w, suffix);
}

static gboolean
class_match (const gchar *c, const gchar *w)
{
  glong len = g_utf8_strlen (w, -1);

  if (strcmp (c, "gen") == 0)
    return in (gen_w, w);
  if (strcmp (c, "acc") == 0)
    return in (acc_w, w);
  if (strcmp (c, "num") == 0)
    {
      for (const gchar *p = w; *p != '\0'; p++)
        if (!g_ascii_isdigit (*p))
          return FALSE;
      return *w != '\0';
    }
  if (strcmp (c, "loc") == 0)          /* "этом", "пятом", "прошлом" */
    return len >= 4 && (ends (w, "ом") || ends (w, "ем"));
  if (strcmp (c, "count") == 0)
    return in (two_m, w);
  /* these look at more than one word, see above_all() */
  if (strcmp (c, "countadj") == 0 || strcmp (c, "approx") == 0 || strcmp (c, "nil") == 0
      || strcmp (c, "none") == 0 || strcmp (c, "price") == 0 || strcmp (c, "same") == 0)
    return FALSE;
  if (strcmp (c, "inf") == 0)
    {
      static const gchar *const tail[] = { "ать", "ять", "еть", "ить", "уть", "ыть", "оть", "ться", NULL };

      for (guint i = 0; len >= 4 && tail[i] != NULL; i++)
        if (ends (w, tail[i]))
          return TRUE;
      return FALSE;
    }
  if (strcmp (c, "pl") == 0)
    {
      static const gchar *const soft[] = { "нние", "шние", "дние", "тние", "жние", "рние", "иние", NULL };

      if (in (pl_w, w))
        return TRUE;
      /* nouns with the ending of an adjective */
      if (g_str_has_suffix (w, "личие") || strcmp (w, "величие") == 0)
        return FALSE;
      if (len < 4)
        return FALSE;
      if (ends (w, "ые"))
        return TRUE;
      if (ends (w, "ие"))
        {
          gunichar k = g_utf8_get_char (g_utf8_offset_to_pointer (w, len - 3));

          if (k != 0 && g_utf8_strchr ("кгхжшчщ", -1, k) != NULL)
            return TRUE;
          for (guint i = 0; soft[i] != NULL; i++)
            if (ends (w, soft[i]))
              return TRUE;
        }
      return FALSE;
    }
  if (strcmp (c, "fem") == 0)
    {
      if (in (fem_w, w))
        return TRUE;
      if (in (fem_stop, w) || len < 4)
        return FALSE;
      if (ends (w, "мой") && !in (fem_ok, w))
        return FALSE;
      return ends (w, "ой") || ends (w, "ней") || ends (w, "шей") || ends (w, "жей");
    }
  if (strcmp (c, "mgen") == 0)
    return len >= 4 && !in (mgen_stop, w) && (ends (w, "ого") || ends (w, "его"));
  return FALSE;
}

static gboolean
known_class (const gchar *c)
{
  static const gchar *const names[] = { "gen", "acc", "num", "pl", "fem", "mgen", "loc", "inf", "count",
                                        "countadj", "approx", "nil", "none", "price",
                                        "same", NULL };
  return in (names, c);
}

/* t without "<" / ">" */
static gboolean
trig_match (const gchar *t, const gchar *w)
{
  gsize n = strlen (t);

  if (*t == '@')
    return class_match (t + 1, w);
  if (n > 0 && t[n - 1] == '*')
    return strncmp (w, t, n - 1) == 0;
  return strcmp (t, w) == 0;
}

static void
line_free (gpointer p)
{
  Line *l = p;

  for (guint i = 0; i < l->n; i++)
    {
      g_free (l->senses[i].sense);
      g_strfreev (l->senses[i].trig);
    }
  g_free (l->senses);
  g_free (l);
}

/* the sense applied to form: "рук+" + "и"; NULL if it does not fit */
static gchar *
sense_form (const gchar *sense, const gchar *form)
{
  const gchar *plus = strchr (sense, '+');
  GString *bare;
  gchar *v = NULL;

  if (plus == NULL || strchr (plus + 1, '+') != NULL)
    return NULL;
  bare = g_string_new_len (sense, plus - sense);
  g_string_append (bare, plus + 1);
  if (g_str_has_prefix (form, bare->str))
    v = g_strconcat (sense, form + bare->len, NULL);
  g_string_free (bare, TRUE);
  return v;
}

void
ru_homo_rules_free (RuHomoRules *r)
{
  if (r == NULL)
    return;
  g_hash_table_unref (r->forms);
  g_ptr_array_unref (r->lines);
  g_free (r);
}

RuHomoRules *
ru_homo_rules_parse (const gchar *const *lines, GError **error)
{
  RuHomoRules *r = g_new0 (RuHomoRules, 1);

  r->lines = g_ptr_array_new_with_free_func (line_free);
  r->forms = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
                                    (GDestroyNotify) g_ptr_array_unref);
  for (guint ln = 0; lines[ln] != NULL; ln++)
    {
      gchar **parts = g_strsplit (lines[ln], "|", -1), **forms;
      Line *l;
      guint np = g_strv_length (parts);

      if (np < 2)
        {
          g_set_error (error, RULES_ERROR, 1, "rule %u: no sense: %s", ln + 1, lines[ln]);
          g_strfreev (parts);
          ru_homo_rules_free (r);
          return NULL;
        }
      l = g_new0 (Line, 1);
      l->senses = g_new0 (Sense, np - 1);
      g_ptr_array_add (r->lines, l);
      for (guint k = 1; k < np; k++)
        {
          gchar *colon = strchr (parts[k], ':');
          Sense *s = &l->senses[l->n++];

          if (colon != NULL)
            {
              *colon = '\0';
              s->sense = g_strstrip (g_strdup (parts[k]));
              s->trig = g_strsplit_set (g_strstrip (colon + 1), " \t", -1);
            }
          if (colon == NULL || *s->sense == '\0' || s->trig[0] == NULL || *s->trig[0] == '\0')
            {
              g_set_error (error, RULES_ERROR, 1, "rule %u: bad sense: %s", ln + 1, lines[ln]);
              g_strfreev (parts);
              ru_homo_rules_free (r);
              return NULL;
            }
          for (gchar **t = s->trig; *t != NULL; t++)
            {
              const gchar *c = *t + (**t != '\0' && strchr ("<>&!", **t) != NULL);

              if (*c == '\0' || **t == '\0' || (*c == '@' && !known_class (c + 1)))
                {
                  g_set_error (error, RULES_ERROR, 1, "rule %u: bad trigger \"%s\"", ln + 1, *t);
                  g_strfreev (parts);
                  ru_homo_rules_free (r);
                  return NULL;
                }
            }
        }
      forms = g_strsplit_set (g_strstrip (parts[0]), " \t", -1);
      for (gchar **f = forms; *f != NULL; f++)
        {
          GPtrArray *a;

          if (**f == '\0')
            continue;
          for (guint k = 0; k < l->n; k++)
            {
              gchar *v = sense_form (l->senses[k].sense, *f);

              if (v == NULL)
                {
                  g_set_error (error, RULES_ERROR, 1, "rule %u: sense %s does not fit %s", ln + 1,
                               l->senses[k].sense, *f);
                  g_strfreev (forms);
                  g_strfreev (parts);
                  ru_homo_rules_free (r);
                  return NULL;
                }
              g_free (v);
            }
          if ((a = g_hash_table_lookup (r->forms, *f)) == NULL)
            {
              a = g_ptr_array_new ();
              g_hash_table_insert (r->forms, g_strdup (*f), a);
            }
          g_ptr_array_add (a, l);
        }
      g_strfreev (forms);
      g_strfreev (parts);
    }
  return r;
}

RuHomoRules *
ru_homo_rules_builtin (void)
{
  static gsize once;
  static RuHomoRules *r;

  if (g_once_init_enter (&once))
    {
      GError *error = NULL;

      if ((r = ru_homo_rules_parse (builtin, &error)) == NULL)
        {
          g_printerr ("ru-homograph-rules: %s\n", error->message);
          g_error_free (error);
        }
      g_once_init_leave (&once, 1);
    }
  return r;
}

gboolean
ru_homo_rules_has (RuHomoRules *r, const gchar *word)
{
  return r != NULL && word != NULL && g_hash_table_contains (r->forms, word);
}

void
ru_homo_rules_foreach (RuHomoRules *r, RuHomoRulesFunc func, gpointer data)
{
  GHashTableIter it;
  gpointer key, value;

  if (r == NULL)
    return;
  g_hash_table_iter_init (&it, r->forms);
  while (g_hash_table_iter_next (&it, &key, &value))
    {
      GPtrArray *a = value;

      for (guint i = 0; i < a->len; i++)
        {
          Line *l = a->pdata[i];

          for (guint k = 0; k < l->n; k++)
            {
              gchar *v = sense_form (l->senses[k].sense, key);
              func (key, v, data);
              g_free (v);
            }
        }
    }
}

/* the words [lo, hi) of the clause around i: no punctuation crossed, at
 * most max words away */
static void
clause (const gboolean *punct, guint n, guint i, guint max, guint *lo, guint *hi)
{
  *lo = i;
  while (*lo > 0 && i - *lo < max && !punct[*lo])
    (*lo)--;
  *hi = i + 1;
  while (*hi < n && *hi - i <= max && !punct[*hi])
    (*hi)++;
}

static gboolean
has_trigger (const Sense *s, const gchar *trigger)
{
  return g_strv_contains ((const gchar *const *) s->trig, trigger);
}

static gboolean
adjective_like (const gchar *w)
{
  return (g_utf8_strlen (w, -1) >= 4
          && (ends (w, "ые") || ends (w, "ие") || ends (w, "ых") || ends (w, "их")))
         || strcmp (w, "и") == 0 || strcmp (w, "его") == 0 || strcmp (w, "ее") == 0
         || strcmp (w, "их") == 0;
}

/* a predicate in the plural, by its ending */
static gboolean
plural_predicate (const gchar *w)
{
  static const gchar *const part[] = { "ены", "аны", "яны", "уты", "иты", "ыты", "яты", NULL };
  static const gchar *const pres[] = { "ют", "ят", "ут", "ат", "ются", "ятся", "утся", "атся", NULL };
  static const gchar *const not_past[] = { "если", "или", "земли", "цели", "рубли", "соли", "роли", NULL };
  glong len = g_utf8_strlen (w, -1);

  if (strcmp (w, "были") == 0)
    return TRUE;
  for (guint i = 0; len >= 5 && part[i] != NULL; i++)
    if (ends (w, part[i]))
      return TRUE;
  if (len >= 4 && (ends (w, "ли") || ends (w, "лись")))
    return !in (not_past, w);
  for (guint i = 0; len >= 5 && pres[i] != NULL; i++)
    if (ends (w, pres[i]))
      return TRUE;
  return FALSE;
}

/* the predicate that says words[i] is a plural subject or object, or NULL;
 * not for "дома": "мы были дома", "дома ждали" are the adverb */
static const gchar *
plural_agreement (gchar **words, const gboolean *punct, guint n, guint i)
{
  guint j = i;

  if (strcmp (words[i], "дома") == 0)
    return NULL;
  while (j > 0 && !punct[j] && adjective_like (words[j - 1]))
    j--;
  if (j > 0 && !punct[j])
    return strcmp (words[j - 1], "были") == 0 ? words[j - 1] : NULL;
  if (i + 1 < n && !punct[i + 1] && plural_predicate (words[i + 1]))
    return words[i + 1];
  return NULL;
}

/* a numeral of list before words[i], only adjectives and the like between */
static const gchar *
numeral_before (const gchar *const *list, gchar **words, const gboolean *punct, guint i)
{
  for (guint j = i; j > 0 && !punct[j]; j--)
    {
      const gchar *w = words[j - 1];

      if (in (list, w))
        return w;
      if (!adjective_like (w))
        break;
    }
  return NULL;
}

/* a "!" word of the sense up to FAR words from i */
/* a "!" word near i, but not beyond another occurrence of the word: in "на
 * горе стоит замок, этот замок стоит пятьсот рублей" the price is the second
 * one's */
static gboolean
vetoed (const Sense *s, gchar **words, guint n, guint i)
{
  guint lo = i > FAR ? i - FAR : 0, hi = MIN (n, i + FAR + 1);

  for (guint w = lo; w < i; w++)
    if (strcmp (words[w], words[i]) == 0)
      lo = w + 1;
  for (guint w = i + 1; w < hi; w++)
    if (strcmp (words[w], words[i]) == 0)
      hi = w;

  for (gchar **t = s->trig; *t != NULL; t++)
    if (**t == '!')
      for (guint w = lo; w < hi; w++)
        if (w != i && trig_match (*t + 1, words[w]))
          return TRUE;
  return FALSE;
}

/* "пятьсот рублей": a numeral in words */
static gboolean
numeral_word (const gchar *w)
{
  static const gchar *const names[] = {
    "один", "одну", "одна", "два", "две", "три", "четыре", "пять", "шесть", "семь", "восемь",
    "девять", "десять", "одиннадцать", "двенадцать", "тринадцать", "четырнадцать", "пятнадцать",
    "шестнадцать", "семнадцать", "восемнадцать", "девятнадцать", "двадцать", "тридцать", "сорок",
    "пятьдесят", "шестьдесят", "семьдесят", "восемьдесят", "девяносто", "сто", "двести", "триста",
    "четыреста", "пятьсот", "шестьсот", "семьсот", "восемьсот", "девятьсот", "полтора",
    "несколько", NULL };

  return g_strv_contains (names, w);
}

/* a sum of money, or "cheaper" / "dearer", in the clause around i */
static const gchar *
price_near (gchar **words, const gboolean *punct, guint n, guint i)
{
  guint lo, hi;

  clause (punct, n, i, n, &lo, &hi);
  for (guint w = lo; w < hi; w++)
    {
      const gchar *x = words[w], *prev = w > lo ? words[w - 1] : NULL;

      if (strcmp (x, "дешевле") == 0 || strcmp (x, "дороже") == 0)
        return x;
      if (prev != NULL
          && (g_str_has_prefix (x, "рубл") || g_str_has_prefix (x, "доллар") || strcmp (x, "евро") == 0)
          && (class_match ("num", prev) || numeral_word (prev) || g_str_has_prefix (prev, "тысяч")
              || g_str_has_prefix (prev, "миллион") || g_str_has_prefix (prev, "миллиард")))
        return x;
    }
  return NULL;
}

/* the word that triggers a rule standing above all others, or NULL */
static const gchar *
above_all (const Sense *s, gchar **words, const gboolean *punct, guint n, guint i)
{
  const gchar *prev = i > 0 && !punct[i] ? words[i - 1] : NULL;
  const gchar *w;

  if (prev != NULL && has_trigger (s, "<@count") && class_match ("count", prev))
    return prev;
  if (has_trigger (s, "<@countadj") && (w = numeral_before (two_m, words, punct, i)) != NULL)
    return w;
  if (has_trigger (s, ">@approx") && i + 1 < n && !punct[i + 1]
      && (strcmp (words[i + 1], "два") == 0 || strcmp (words[i + 1], "три") == 0
          || strcmp (words[i + 1], "четыре") == 0)
      && (prev == NULL || !(class_match ("gen", prev) || class_match ("mgen", prev))))
    return words[i + 1];
  if (prev != NULL && (has_trigger (s, "<@nil") || has_trigger (s, "<@none"))
      && strcmp (prev, "одного") == 0 && i > 1 && !punct[i - 1] && strcmp (words[i - 2], "ни") == 0)
    return words[i - 2];
  if (prev != NULL && has_trigger (s, "<@nil"))
    {
      guint lo, hi;

      if (strcmp (prev, "ни") == 0)
        return prev;
      /* "и следа не осталось", not "отпечатка и следа" */
      clause (punct, n, i, NEAR, &lo, &hi);
      for (guint k = lo; strcmp (prev, "и") == 0 && k < hi; k++)
        if (strcmp (words[k], "не") == 0 || strcmp (words[k], "нет") == 0)
          return prev;
    }
  if (has_trigger (s, "@price"))
    return price_near (words, punct, n, i);
  return NULL;
}

/* the last earlier occurrence of words[i], when "этот" or "тот" stands before
 * this one (an adjective between is fine); -1 without */
static int
referred_to (gchar **words, const gboolean *punct, guint i)
{
  static const gchar *const demonstratives[] = {
    "этот", "эта", "эти", "этого", "этой", "этому", "эту", "этим", "этом", "этих",
    "тот", "та", "те", "того", "той", "тому", "ту", "том", "тех", NULL };
  /* of an adjective between: "этот старый замок" */
  static const gchar *const endings[] = {
    "ый", "ий", "ой", "ая", "яя", "ое", "ее", "ые", "ие", "ых", "их", "ым", "им", "ого", "его",
    "ому", "ему", "ую", "юю", "ей", "ом", "ем", "ыми", "ими", NULL };
  guint k = i;

  if (k > 1 && !punct[k] && !g_strv_contains (demonstratives, words[k - 1]))
    for (guint e = 0; endings[e] != NULL; e++)
      if (g_utf8_strlen (words[k - 1], -1) > 3 && ends (words[k - 1], endings[e]))
        {
          k--;
          break;
        }
  if (k == 0 || punct[k] || !g_strv_contains (demonstratives, words[k - 1]))
    return -1;
  for (int j = (int) k - 2; j >= 0; j--)
    if (strcmp (words[j], words[i]) == 0)
      return j;
  return -1;
}

gchar *
ru_homo_rules_decide (RuHomoRules *r, gchar **words, const gboolean *punct, guint n, guint i,
                      const gchar **why)
{
  GPtrArray *a;
  const gchar *got = NULL, *got_why = NULL;
  gboolean two = FALSE;

  if (why != NULL)
    *why = NULL;
  if (r == NULL || i >= n || (a = g_hash_table_lookup (r->forms, words[i])) == NULL)
    return NULL;
  for (guint li = 0; li < a->len; li++)
    {
      Line *l = a->pdata[li];
      int j;

      for (guint k = 0; k < l->n; k++)
        if (has_trigger (&l->senses[k], "@same") && (j = referred_to (words, punct, i)) >= 0)
          {
            gchar *before = ru_homo_rules_decide (r, words, punct, n, j, why);

            if (before != NULL)
              return before;
          }
    }
  for (guint li = 0; li < a->len; li++)
    {
      Line *l = a->pdata[li];

      for (guint k = 0; k < l->n; k++)
        {
          const gchar *w = above_all (&l->senses[k], words, punct, n, i);

          if (w != NULL)
            {
              if (why != NULL)
                *why = w;
              return sense_form (l->senses[k].sense, words[i]);
            }
        }
    }
  for (guint li = 0; li < a->len; li++)
    {
      Line *l = a->pdata[li];

      for (guint k = 0; k < l->n; k++)
        {
          const Sense *s = &l->senses[k];
          const gchar *num = NULL;

          if (!has_trigger (s, "<@gen"))
            continue;
          if (has_trigger (s, "<@fem"))
            num = numeral_before (two_f, words, punct, i);
          if (num == NULL && has_trigger (s, "<@mgen"))
            num = numeral_before (two_m, words, punct, i);
          if (num != NULL)
            {
              if (why != NULL)
                *why = num;
              return sense_form (s->sense, words[i]);
            }
        }
    }
  for (int pass = 0; pass < 2 && got == NULL; pass++)
    {
      guint lo, hi;

      if (pass == 0)
        clause (punct, n, i, NEAR, &lo, &hi);
      else
        lo = i > FAR ? i - FAR : 0, hi = MIN (n, i + FAR + 1);
      for (guint li = 0; li < a->len; li++)
        {
          Line *l = a->pdata[li];

          for (guint k = 0; k < l->n; k++)
            {
              const Sense *s = &l->senses[k];

              const gchar *agrees = has_trigger (s, "<@pl")
                                    ? plural_agreement (words, punct, n, i) : NULL;

              if (agrees != NULL)
                {
                  if (got != NULL && strcmp (got, s->sense) != 0)
                    two = TRUE;
                  got = s->sense;
                  got_why = agrees;
                }
              for (gchar **t = s->trig; agrees == NULL && *t != NULL; t++)
                {
                  gboolean ok = FALSE;

                  if (**t == '!')
                    continue;
                  if (**t == '&')
                    {
                      for (guint w = lo; w < hi && !ok; w++)
                        ok = w != i && trig_match (*t + 1, words[w]);
                      ok = ok && !vetoed (s, words, n, i);
                    }
                  else if (**t == '<')
                    ok = i > 0 && !punct[i] && trig_match (*t + 1, words[i - 1])
                         /* "с которой стороны", but "на которой стороны сверили" */
                         && !(strcmp (words[i - 1], "которой") == 0 && strcmp (*t + 1, "@fem") == 0
                              && !(i > 1 && class_match ("gen", words[i - 2])));
                  else if (**t == '>')
                    ok = i + 1 < n && !punct[i + 1] && trig_match (*t + 1, words[i + 1]);
                  else
                    for (guint w = lo; w < hi && !ok; w++)
                      ok = w != i && trig_match (*t, words[w]);
                  if (ok)
                    {
                      if (got != NULL && strcmp (got, s->sense) != 0)
                        two = TRUE;
                      got = s->sense;
                      got_why = *t;
                      break;
                    }
                }
            }
        }
    }
  if (got == NULL || two)
    return NULL;
  if (why != NULL)
    *why = got_why;
  return sense_form (got, words[i]);
}
