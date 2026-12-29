package org.wangshu.ime;

import java.time.DateTimeException;
import java.time.LocalDate;
import java.util.regex.MatchResult;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.function.Function;

/** Deterministic transcription formatting for bounded, explicit Chinese numeric contexts. */
final class VoiceNumberFormat {
    private static final String DIGITS = "0-9零〇一二三四五六七八九";
    private static final String INTEGER = DIGITS + "两十百千万亿";
    private static final String NUMBER = INTEGER + "点负";
    private static final String UNIT = "摄氏度|度|公斤|千克|克|公里|英里|厘米|毫米|米|毫升|升|小时|个|件|元";
    private static final String PERCENT_PREFIX = "百分之";
    // Only convert the lower endpoint after a measurement cue and a normalized upper endpoint.
    private static final Pattern MEASURE_RANGE = Pattern.compile(
            "(步行|走了|行驶|距离为|距离是|气温在|温度在)(负?)([" + INTEGER + "]{1,20})"
            + "(?:点([" + DIGITS + "]{1,12}))?(?=[到至]-?[0-9]+(?:[.][0-9]+)?(?:" + UNIT + "))");
    private static final Pattern DATE = Pattern.compile("(?<![" + NUMBER + "])([" + DIGITS
            + "]{4})年([" + INTEGER + "]{1,3})月([" + INTEGER + "]{1,3})([日号])");
    // Keep the cue in the match so it survives formatting. Bare years need a clause boundary and comma.
    private static final Pattern CALENDAR_YEAR = Pattern.compile(
            "((?:生于|建于|成立于|始于|截至|直到)|(?:^|[。！？!?；;])[ \\t]*)"
            + "((?:一[〇零一二三四五六七八九]{3}|二[〇零][〇零一二三四五六七八九]{2}))年");
    private static final Pattern YEAR_EVENT = Pattern.compile(
            "(?:(?![〇零一二三四五六七八九十百千万亿两年月日号级級龄齡代至到])"
            + "[\u3400-\u9fff]){2,6}[前后时]");
    private static final Pattern IDENTIFIER = Pattern.compile(
            "((?:验证码|邮编|编号|序列号)(?:是|为|[：:])\\s*)([" + DIGITS
                    + "]{1,20})(?=\\s*(?:[。！？!?，,；;]|$))");
    private static final Pattern QUANTITY = Pattern.compile("(?<![" + NUMBER + "A-Za-z.])"
            + "(负?[" + INTEGER + "]{1,20}?)(?:点([" + DIGITS + "]{1,12}))?"
            + "(?=" + UNIT + ")");
    private static final Pattern PERCENT = Pattern.compile("(负?)" + PERCENT_PREFIX + "(负?)(["
            + INTEGER + "]{1,20})(?:[点.]([" + DIGITS + "]{1,12}))?"
            + "(?![" + NUMBER + ".%％]|" + UNIT + "|[到至](?!负?" + PERCENT_PREFIX + ")[" + NUMBER + "])");

    private static final String SPORT_NUMBER = "[" + DIGITS + "两兩十百]{1,5}";
    private static final String SPORT_BOUNDARY = "[。！？!?，,；;：:、）)]|\\.(?=[ \\t]|$)|$";
    private static final Pattern SCORE = Pattern.compile(
            "(比分[ \\t]*(?:将会是|將會是|将是|將是|会是|會是|是|为|為|[：:])?[ \\t]*)"
            + "(" + SPORT_NUMBER + ")([ \\t]*比[ \\t]*)(" + SPORT_NUMBER + ")"
            + "(?=[ \\t]*(?:" + SPORT_BOUNDARY + "|[结結]束|告[终終]|[领領]先|落[后後]|"
            + "[获獲][胜勝]|取[胜勝]|[险險][胜勝]|[战戰][胜勝平]|打平|[击擊][败敗]|不[敌敵]|淘汰))");
    private static final Pattern STREAK = Pattern.compile(
            "((?:连[胜败输]|連[勝敗輸])[ \\t]*)(" + SPORT_NUMBER + ")([ \\t]*[场場局])"
            + "(?=[ \\t]*(?:" + SPORT_BOUNDARY + "|比[赛賽]|[后後]|以[来來]|"
            + "的(?:局面|[记記纪紀][录錄]|[战戰][绩績]|球[队隊])))");

    private VoiceNumberFormat() { }

    static String apply(String raw) {
        if (raw.length() > 8192) return raw;
        String dates = rewrite(DATE, raw, match -> formatDate(match, raw));
        String years = rewrite(CALENDAR_YEAR, dates, match -> formatYear(match, dates));
        String identifiers = rewrite(IDENTIFIER, years, match -> match.group(1) + digits(match.group(2)));
        String percentages = rewrite(PERCENT, identifiers, match -> formatPercent(match, identifiers));
        String singles = rewrite(QUANTITY, percentages, match -> formatQuantity(match, percentages));
        String quantities = rewrite(MEASURE_RANGE, singles, match -> {
            long lower = integer(match.group(3));
            if (lower < 0 || structuredNumberStart(singles, match.start())) return match.group();
            return match.group(1) + (match.group(2).isEmpty() ? "" : "-") + lower
                    + (match.group(4) == null ? "" : "." + digits(match.group(4)));
        });
        String scores = rewrite(SCORE, quantities, match -> {
            if (!sportCue(quantities, match.start())) return match.group();
            long first = sportNumber(match.group(2));
            long second = sportNumber(match.group(4));
            return first < 0 || second < 0 ? match.group()
                    : match.group(1) + first + match.group(3) + second;
        });
        return rewrite(STREAK, scores, match -> {
            if (!sportCue(scores, match.start())) return match.group();
            long count = sportNumber(match.group(2));
            return count <= 0 ? match.group() : match.group(1) + count + match.group(3);
        });
    }

    private static boolean sportCue(String text, int start) {
        return !structuredNumberStart(text, start)
                && (start == 0 || "对對占".indexOf(text.charAt(start - 1)) < 0);
    }

    private static long sportNumber(String text) {
        String number = text.replace('兩', '两');
        boolean hasArabic = number.chars().anyMatch(c -> c >= '0' && c <= '9');
        if (hasArabic && !number.matches("[0-9]+")) return -1;
        if (number.length() > 1 && digit(number.charAt(0)) == 0) return -1;
        long value = integer(number);
        return value <= 999 ? value : -1;
    }

    private static String rewrite(Pattern pattern, String text, Function<MatchResult, String> format) {
        Matcher match = pattern.matcher(text);
        if (!match.find()) return text;
        StringBuilder result = new StringBuilder(text.length());
        int cursor = 0;
        do {
            result.append(text, cursor, match.start()).append(format.apply(match));
            cursor = match.end();
        } while (match.find());
        return result.append(text, cursor, text.length()).toString();
    }

    private static String formatYear(MatchResult match, String text) {
        int end = match.end();
        String cue = match.group(1);
        boolean comma = end < text.length() && "，,".indexOf(text.charAt(end)) >= 0;
        boolean anchored = cue.endsWith("于") || cue.equals("截至") || cue.equals("直到");
        boolean ended = end == text.length() || "。！？!?；;".indexOf(text.charAt(end)) >= 0;
        if (comma || (anchored && (ended || YEAR_EVENT.matcher(text).region(end, text.length()).lookingAt()))) {
            return cue + digits(match.group(2)) + "年";
        }
        return match.group();
    }

    private static String formatDate(MatchResult match, String text) {
        if (embeddedDateOrPercent(text, match)) return match.group();
        int year = Integer.parseInt(digits(match.group(1)));
        long month = dateField(match.group(2));
        long day = dateField(match.group(3));
        if (year == 0 || month < 1 || month > 12 || day < 1 || day > 31) return match.group();
        try {
            LocalDate.of(year, (int) month, (int) day);
            return year + "年" + month + "月" + day + match.group(4);
        } catch (DateTimeException invalidDate) {
            return match.group();
        }
    }

    private static long dateField(String value) {
        if (value.length() == 2 && digit(value.charAt(0)) == 0 && digit(value.charAt(1)) >= 0) {
            return digit(value.charAt(1));
        }
        return integer(value);
    }

    private static String formatPercent(MatchResult match, String text) {
        if (embeddedDateOrPercent(text, match)) return match.group();
        boolean leadingMinus = !match.group(1).isEmpty();
        boolean internalMinus = !match.group(2).isEmpty();
        if (leadingMinus && internalMinus) return match.group();
        String whole = match.group(3);
        long value = whole.equals("百") ? 100 : integer(whole);
        if (value < 0) return match.group();
        String fraction = match.group(4);
        return (leadingMinus || internalMinus ? "-" : "") + value
                + (fraction == null ? "" : "." + digits(fraction)) + "%";
    }

    // Only an exact, unmodified 一 before a classifier reaches this rule.
    // A direction can belong to the preceding verb or location (剩下, 桌上).
    private static boolean lexicalOne(String text, int start) {
        char unit = text.charAt(start + 1);
        if (unit != '个' && unit != '件') return false;
        int left = start;
        while (left > 0 && (text.charAt(left - 1) == ' ' || text.charAt(left - 1) == '\t')) left--;
        char previous = left == 0 ? '\0' : text.charAt(left - 1);
        int end = start + 2;
        // Before a pause, 红色的一个 is a count. A following noun can form 的一个样品.
        if (previous == '的' && end < text.length()
                && text.charAt(end) >= '\u4e00' && text.charAt(end) <= '\u9fff')
            return true;
        if ("每任同另这那哪某第逐又".indexOf(previous) >= 0 || text.startsWith("没有", left - 2))
            return true;
        if ("上下前后".indexOf(previous) >= 0) {
            if (left == 1) return true;
            char cue = text.charAt(left - 2);
            if (" \t\r\n，。！？：、；,;:!?“‘（(".indexOf(cue) >= 0) return true;
            if (text.startsWith("最后", left - 2) || text.startsWith("最前", left - 2)) return true;
            if ("把与和同跟比从到是的或及".indexOf(cue) >= 0
                    || "看读听说查选等播讲谈念翻跳转轮挑问论".indexOf(cue) >= 0) return true;
        }

        // Repeated classifiers, including 一个接一个. Do not split 十一个.
        if (end < text.length() && text.charAt(end) == unit) {
            // The second classifier can start a noun (个人, 件号, 件数).
            if (end + 1 >= text.length()) return true;
            char tail = text.charAt(end + 1);
            if (unit == '个') return "人性体案别税例股".indexOf(tail) < 0;
            if (tail == '数') {
                // A result or aspect after 数 makes it a verb (一件件数清).
                return end + 2 >= text.length()
                        || "清完好过着到出一，。！？、,.!?".indexOf(text.charAt(end + 2)) >= 0;
            }
            return "号重价码名型".indexOf(tail) < 0;
        }
        int next = end + classifierLink(text, end);
        if (next + 1 < text.length() && text.charAt(next) == '一' && text.charAt(next + 1) == unit)
            return true;
        int prior = start;
        if (text.startsWith("接着", prior - 2)) prior -= 2;
        else if (prior > 0 && classifierLink(text, prior - 1) == 1) prior--;
        if (prior >= 2 && text.charAt(prior - 2) == '一' && text.charAt(prior - 1) == unit
                && (prior == 2 || (digit(text.charAt(prior - 3)) < 0
                        && "两十百千万亿点负".indexOf(text.charAt(prior - 3)) < 0))) return true;

        if (text.startsWith("不落", end) || (end + 1 < text.length()
                && "也都".indexOf(text.charAt(end)) >= 0 && "别不没未无".indexOf(text.charAt(end + 1)) >= 0))
            return true;
        if (text.startsWith("在", end) && (left == 0 || "，,。！？!?；;：:、".indexOf(previous) >= 0))
            return true;
        // Skip horizontal space within one spoken clause.
        int word = end;
        while (word < text.length() && (text.charAt(word) == ' ' || text.charAt(word) == '\t')) word++;
        // An identifying predicate needs a subject or a description.
        // Preserve numeric answers ending in “是一个”.
        if (previous == '是' && word < text.length()) {
            char head = text.charAt(word);
            boolean subject = left >= 2 && "这那我你他她它谁就只也真才便".indexOf(text.charAt(left - 2)) >= 0;
            int limit = word;
            while (limit < text.length() && limit - word < 10) {
                char c = text.charAt(limit);
                if (c < '\u4e00' || c > '\u9fff' || digit(c) >= 0) break;
                limit++;
            }
            int modifier = word;
            while (modifier < limit && text.charAt(modifier) != '的') modifier++;
            boolean description = modifier >= word + 2 && modifier + 1 < limit;
            if (head >= '\u4e00' && head <= '\u9fff' && digit(head) < 0
                    && (subject || description)
                    && !text.startsWith("小时", word) && "月年季度周".indexOf(head) < 0
                    && !text.startsWith("还是", word) && !text.startsWith("或者", word)
                    && !text.startsWith("人次", word) && !text.startsWith("人份", word)) return true;
        }
        // A solitary action has a subject or intent before 一个人. Bare 人数 and
        // counters such as 一个人次 still use the quantitative formatter.
        if (unit == '个' && text.startsWith("人", word) && !text.startsWith("人次", word)
                && !text.startsWith("人份", word) && !text.startsWith("人头", word)) {
            if ("我你他她它谁".indexOf(previous) >= 0 || text.startsWith("自己", left - 2)
                    || text.startsWith("习惯", left - 2) || text.startsWith("喜欢", left - 2)
                    || text.startsWith("宁愿", left - 2) || text.startsWith("打算", left - 2)
                    || (previous == '想' && left >= 2 && "我你他她谁".indexOf(text.charAt(left - 2)) >= 0)
                    || text.startsWith("的时候", word + 1)) return true;
        }
        if (previous == '是' || previous == '有') {
            if (text.startsWith("很", end) || text.startsWith("非常", end) || text.startsWith("挺", end)
                    || text.startsWith("比较", end) || text.startsWith("值得", end)) return true;
        }
        return topicOne(text, left, start);
    }

    // Bare 一 can introduce a topic without specifying a quantity. Require
    // both the introducing verb and the noun, and keep explicit counts numeric.
    private static final Pattern IDIOM = Pattern.compile(
            "个(?:劲儿|劲地|不留神|不小心|不当心|顶俩)");
    private static final Pattern TOPIC = Pattern.compile(
            "(?:个[ \\t]{0,4}(?:问题|疑问|建议|意见|想法|主意|办法|道理|变化|习惯|看法|思路|念头|愿望|话题|感受|角度|故事|梦)|件[ \\t]{0,4}(?:事情|[大小好坏怪难喜幸趣乐憾急新真]?事))(?=$|[ \\t，。！？!?；;：:,.…“”‘’）呀啊吗呢吧哦么没得想要跟需来去看让能可会真就很挺])");
    private static final Pattern INTRODUCER = Pattern.compile(
            "(?:有|问[你您我他她]?|提[出到]?|请教|想[到起出]?|发现|听说|[遇碰]到|产生|换|商量|讨论|说|讲|聊|分享|明白|悟出|做|告诉[你您我他她]?|当成|是|带来|抱着)了?$");
    private static final Pattern QUOTA = Pattern.compile(
            "(?:[每各只仅限共剩缺差均总]|[合累统]计|数量|最多|最少|至少|至多|(?:^|[^能])不能|不超|需要|允许|正好|刚好|恰好|[0-9一二三四五六七八九十两][人组次个件项])[\u4e00-\u9fff \\t]{0,10}$");
    private static final Pattern COUNT_FOLLOWS = Pattern.compile(
            "[ \\t]{0,2}(?:就(?:够|行|可以)|即可|[以之][内上下]|为限|还是|或者|[和及与或、]?[0-9一二三四五六七八九十两][个件])");

    private static boolean topicOne(String text, int left, int start) {
        if (IDIOM.matcher(text).region(start + 1, text.length()).lookingAt()) return true;
        Matcher noun = TOPIC.matcher(text).region(start + 1, text.length());
        if (!noun.lookingAt()) return false;
        int from = Math.max(0, left - 12);
        return INTRODUCER.matcher(text).region(from, left).find()
                && !QUOTA.matcher(text).region(from, left).find()
                && !COUNT_FOLLOWS.matcher(text).region(noun.end(), text.length()).lookingAt();
    }

    private static int classifierLink(String text, int at) {
        if (text.startsWith("接着", at)) return 2;
        return at < text.length() && "接比又".indexOf(text.charAt(at)) >= 0 ? 1 : 0;
    }

    private static String formatQuantity(MatchResult match, String text) {
        String whole = match.group(1);
        // A rejected percentage owns its numeral. Do not format half of it as a quantity.
        int prefix = match.start() - PERCENT_PREFIX.length();
        if (prefix >= 0 && text.startsWith(PERCENT_PREFIX, prefix)) return match.group();
        if (embeddedQuantity(text, match.start(), whole.startsWith("负"))) return match.group();
        if (match.group(2) == null && whole.equals("一") && lexicalOne(text, match.start()))
            return match.group();
        if (match.group(2) == null && whole.matches("[0-9]+")) return match.group();
        boolean negative = whole.startsWith("负");
        if (negative) whole = whole.substring(1);
        long value = integer(whole);
        String fraction = match.group(2);
        // An isolated zero before a classifier can be lexical, as in 零件.
        if (value < 0 || (value == 0 && fraction == null && !negative)) return match.group();
        return (negative ? "-" : "") + value + (fraction == null ? "" : "." + digits(fraction));
    }

    private static boolean identifierChar(char c) {
        return c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '_'
                || c >= 'Ａ' && c <= 'Ｚ' || c >= 'ａ' && c <= 'ｚ' || c >= '０' && c <= '９' || c == '＿';
    }

    // A complete upper day or percentage can follow a hyphen in prose.
    private static final String RANGE_END = "(?=$|[ \\t\\r\\n，。！？、；：,;!㐀-鿿])";
    private static final Pattern DAY_RANGE = Pattern.compile("-(?:0?[1-9]|[12][0-9]|3[01])[日号]" + RANGE_END);
    private static final Pattern PERCENT_RANGE = Pattern.compile("-[0-9]{1,20}(?:[.][0-9]{1,12})?[%％]" + RANGE_END);

    // Preserve attached code and path components without consuming sentence punctuation.
    private static boolean embeddedDateOrPercent(String text, MatchResult match) {
        int start = match.start(), end = match.end();
        if (structuredNumberStart(text, start) || start > 0 && (identifierChar(text.charAt(start - 1))
                || "＝＋－＃＠／＼＆".indexOf(text.charAt(start - 1)) >= 0)) return true;
        if (end == text.length()) return false;
        char next = text.charAt(end);
        if (identifierChar(next)) {
            int i = end;
            while (i < text.length() && i - end < 2 && ((text.charAt(i) >= '0' && text.charAt(i) <= '9')
                    || (text.charAt(i) >= '０' && text.charAt(i) <= '９'))) i++;
            return !(i > end && i < text.length() && "点时:：".indexOf(text.charAt(i)) >= 0);
        }
        if (end + 1 == text.length() || !identifierChar(text.charAt(end + 1))) return false;
        if (next == '-') {
            char last = text.charAt(end - 1);
            Pattern range = last == '日' || last == '号' ? DAY_RANGE : PERCENT_RANGE;
            return !range.matcher(text).region(end, text.length()).lookingAt();
        }
        if (next == '?') {
            int i = end + 1;
            while (i < text.length() && identifierChar(text.charAt(i))) i++;
            return i < text.length() && text.charAt(i) == '=';
        }
        return ".@/\\#=+-&＝＋－＃＠／＼＆".indexOf(next) >= 0;
    }

    private static boolean structuredNumberStart(String text, int start) {
        if (start == 0) return false;
        char previous = text.charAt(start - 1);
        return previous >= 'A' && previous <= 'Z' || previous >= 'a' && previous <= 'z'
                || digit(previous) >= 0 || "十百千万亿点负.@_/\\#=+-?&%".indexOf(previous) >= 0;
    }

    private static boolean embeddedQuantity(String text, int start, boolean spokenMinus) {
        if (start == 0) return false;
        char previous = text.charAt(start - 1);
        if (spokenMinus && (previous == '+' || previous == '-')) return true;
        if (start < 2 || "@_/\\#=+-?&%".indexOf(previous) < 0) return false;
        char prefix = text.charAt(start - 2);
        return prefix >= 'A' && prefix <= 'Z' || prefix >= 'a' && prefix <= 'z'
                || prefix >= '0' && prefix <= '9' || prefix == '_';
    }

    private static String digits(String text) {
        StringBuilder result = new StringBuilder(text.length());
        for (int index = 0; index < text.length(); index++) {
            result.append((char) ('0' + digit(text.charAt(index))));
        }
        return result.toString();
    }

    private static int digit(char value) {
        if (value >= '0' && value <= '9') return value - '0';
        if (value == '〇') return 0;
        if (value == '两') return 2;
        return "零一二三四五六七八九".indexOf(value);
    }

    private static long integer(String text) {
        if (text.isEmpty()) return -1;
        long total = 0;
        long lastGroup = Long.MAX_VALUE;
        int start = 0;
        for (int index = 0; index < text.length(); index++) {
            long unit = switch (text.charAt(index)) {
                case '亿' -> 100_000_000L;
                case '万' -> 10_000L;
                default -> 0L;
            };
            if (unit == 0) continue;
            if (unit >= lastGroup) return -1;
            int section = section(text.substring(start, index), start != 0);
            if (section <= 0) return -1;
            total += section * unit;
            lastGroup = unit;
            start = index + 1;
        }
        if (start == text.length()) return total;
        String tailText = text.substring(start);
        int tail = section(tailText, start != 0);
        if (start != 0 && (tail <= 0 || (tail < lastGroup / 10 && digit(tailText.charAt(0)) != 0))) {
            return -1;
        }
        return tail < 0 ? -1 : total + tail;
    }

    /** A section is at most 9999, with descending units and explicit skipped-place zeros. */
    private static int section(String text, boolean afterLargeUnit) {
        if (afterLargeUnit && text.length() > 1 && digit(text.charAt(0)) == 0) {
            text = text.substring(1);
        }
        if (text.isEmpty()) return -1;
        int value = 0;
        int pending = -1;
        int previousUnit = 10_000;
        boolean gap = false;
        for (int index = 0; index < text.length(); index++) {
            char current = text.charAt(index);
            int number = digit(current);
            if (number >= 0) {
                if (pending >= 0) {
                    // Arabic digit runs are unambiguous in a quantified context.
                    return text.matches("[0-9]{1,4}") ? Integer.parseInt(text) : -1;
                }
                if (number == 0 && value != 0) {
                    if (gap || index == text.length() - 1) return -1;
                    gap = true;
                } else {
                    pending = number;
                }
                continue;
            }
            int unit = switch (current) {
                case '千' -> 1000;
                case '百' -> 100;
                case '十' -> 10;
                default -> 0;
            };
            if (unit == 0 || unit >= previousUnit) return -1;
            if (pending < 0 && index == 0 && unit == 10) pending = 1;
            if (pending <= 0 || (value != 0 && (unit * 10 != previousUnit) != gap)) return -1;
            value += pending * unit;
            previousUnit = unit;
            pending = -1;
            gap = false;
        }
        if (pending < 0) return value;
        if (value != 0 && (previousUnit > 10) != gap) return -1;
        return value + pending;
    }
}
