package org.wangshu.ime;
import java.util.*;

/** Direct production pure-class tests. No Android layout or recognition claims. */
public final class PresentationPolicyChecks {
    static int checks;
    static void check(boolean ok,String message){checks++;if(!ok)throw new AssertionError(message);}
    static void eq(Object actual,Object expected,String message){check(Objects.equals(actual,expected),message+": "+actual+" != "+expected);}
    static boolean contains(String[] rows,String value){for(int i=0;i<rows.length;i+=2)if(rows[i].equals(value))return true;return false;}
    static void catalog(){
        String[] categories=SymbolPanelCatalog.categories();
        eq(categories[0],SymbolPanelCatalog.DEFAULT_CATEGORY,"common is first/default");eq(categories[1],"英文","English punctuation second");eq(categories[2],"标点","native Chinese punctuation third");
        eq(new HashSet<>(Arrays.asList(categories)).size(),categories.length,"unique categories");
        for(String old:new String[]{"希腊","运算","关系","集合","逻辑","箭头","上下标","分数","标点","表情","颜文字"})check(Arrays.asList(categories).contains(old),"existing category retained "+old);
        categories[0]="mutated";eq(SymbolPanelCatalog.categories()[0],"常用","category array defensive copy");
        for(String category:new String[]{"常用","英文"}){
            String[] rows=SymbolPanelCatalog.builtinSymbols(category);check(rows!=null&&rows.length>0&&rows.length%2==0,"complete symbol/name pairs");Set<String> seen=new HashSet<>();
            for(int i=0;i<rows.length;i+=2){check(seen.add(rows[i]),"no duplicate payload "+category+" "+rows[i]);check(!rows[i].isEmpty()&&!rows[i+1].isEmpty(),"payload/accessibility name nonempty");check(rows[i].codePointCount(0,rows[i].length())==1,"one exact punctuation scalar");}
            check(contains(rows,"_"),"underscore directly available");check(Arrays.asList(Arrays.copyOfRange(rows,0,12)).contains("_"),"underscore first visible six-key row");
            rows[0]="mutated";check(!SymbolPanelCatalog.builtinSymbols(category)[0].equals("mutated"),"symbol array defensive copy");
        }
        String[] ascii=SymbolPanelCatalog.builtinSymbols("英文");int count=0;
        for(char c=33;c<127;c++)if(!Character.isLetterOrDigit(c)){check(contains(ascii,String.valueOf(c)),"ASCII punctuation complete "+c);count++;}
        eq(count,32,"all 32 printable ASCII punctuation characters");eq(ascii.length,64,"no unintended additional English payloads");
        eq(SymbolPanelCatalog.label("标点"),"中文标点","Chinese label discoverable");eq(SymbolPanelCatalog.label("英文"),"英文","English label stable");
        for(String nativeCategory:new String[]{"希腊","标点","表情","unknown"})eq(SymbolPanelCatalog.builtinSymbols(nativeCategory),null,"native/other categories delegate unchanged");
    }
    static void scroll(){
        eq(SymbolPanelCatalog.visibleOffset(0,320,0,72),0,"first tab already visible");
        eq(SymbolPanelCatalog.visibleOffset(0,320,576,648),328,"far selected tab reveals right edge");
        eq(SymbolPanelCatalog.visibleOffset(328,320,72,144),72,"returning left reveals selection");
        eq(SymbolPanelCatalog.visibleOffset(100,320,120,192),100,"visible selected tab does not jump");
        eq(SymbolPanelCatalog.visibleOffset(-5,320,-5,60),0,"negative state clamped");
        eq(SymbolPanelCatalog.visibleOffset(100,0,500,572),100,"unmeasured viewport does not invent offset");
        eq(SymbolPanelCatalog.visibleOffset(0,50,100,172),100,"oversized tab aligns start");
        eq(SymbolPanelCatalog.visibleOffset(Integer.MAX_VALUE-20,100,Integer.MAX_VALUE-10,Integer.MAX_VALUE),Integer.MAX_VALUE-20,"no addition overflow");
        for(int width:new int[]{240,280,320,360,420,600})for(int selected=0;selected<13;selected++)for(int previous=0;previous<13;previous++){
            int left=selected*72,right=left+72,offset=SymbolPanelCatalog.visibleOffset(previous*72,width,left,right);
            check(offset>=0&&left>=offset&&right<=offset+width,"selected tab fully visible "+width+"/"+selected+"/"+previous);
        }
    }
    static void voice(){
        for(String raw:new String[]{"","根号大于等于阿尔法","三点一四一百二十三二零二六年十一月三日","Please send the notes on Monday morning.","我把 Python 保存为 version two。","👩‍💻é\n","_ \\"})for(boolean ready:new boolean[]{false,true}){
            final int[] calls={0};String result=VoiceResultPolicy.RAW.apply(raw,ready,x->{calls[0]++;return "wrong";});
            check(result==raw,"RAW retains exact string object/no normalization");eq(calls[0],0,"RAW never calls converter");
        }
        final int[] calls={0};String raw="根号大于等于阿尔法";VoiceResultPolicy.MathConverter converter=text->{calls[0]++;check(text==raw,"converter receives exact raw");return "√≥α";};
        check(VoiceResultPolicy.MATH_SYMBOLS.apply(raw,false,converter)==raw,"unready dictionary preserves raw");eq(calls[0],0,"no converter while dictionary unavailable");
        eq(VoiceResultPolicy.MATH_SYMBOLS.apply(raw,true,converter),"√≥α","math explicit transform");eq(calls[0],1,"converter exactly once");
        eq(VoiceResultPolicy.fromSetting(2).apply("加热到负十二点〇五摄氏度。",false,converter),
                "加热到-12.05摄氏度。","numeric mode works without dictionary");
        eq(calls[0],1,"numeric mode does not call the math converter");
        eq(VoiceNumberFormat.apply("二〇二四年二月二十九日，称了两千零六克。"),
                "2024年2月29日，称了2006克。","valid leap day and unit positions");
        String yearsAndMiles = "建于一九八四年，误差负两点五英里，编号 A_三英里。";
        eq(VoiceNumberFormat.apply("步行一点五到两英里，气温在负三至两摄氏度。"),
                "步行1.5到2英里，气温在-3至2摄氏度。","shared units on measured ranges");
        eq(VoiceNumberFormat.apply("张三到五公里外接人，周二到三公里外集合。"),
                "张三到5公里外接人，周二到3公里外集合。","preserve names and weekdays before 到");
        eq(VoiceResultPolicy.NUMBERS.apply(yearsAndMiles,false,converter),
                "建于1984年，误差-2.5英里，编号 A_三英里。","calendar cue, mile quantity and protected identifier");
        eq(VoiceResultPolicy.RAW.apply(yearsAndMiles,true,converter),yearsAndMiles,"raw keeps years and miles");
        eq(VoiceResultPolicy.MATH_SYMBOLS.apply(yearsAndMiles,true,text->text),
                yearsAndMiles,"math bypasses year and mile formatting");
        String invalidDateAndRatio = "直到一九八四年二月三十日；百分之六英里。";
        eq(VoiceNumberFormat.apply(invalidDateAndRatio),invalidDateAndRatio,
                "invalid date and percentage attached to a unit stay intact");
        String sport="比分为二十一比二十，球队连胜十五场的纪录。";
        eq(VoiceResultPolicy.NUMBERS.apply(sport,false,converter),"比分为21比20，球队连胜15场的纪录。",
                "format explicit score and consecutive match count");
        eq(VoiceResultPolicy.RAW.apply(sport,true,converter),sport,"raw score stays literal");
        eq(VoiceResultPolicy.MATH_SYMBOLS.apply(sport,true,text->text),sport,"math bypasses score formatting");
        String ambiguousSport="比例为三比二，比分零三比二。提到连胜十五场地。";
        eq(VoiceNumberFormat.apply(ambiguousSport),ambiguousSport,"protect ratio, leading zero and venue");
        String datedRatio="二〇二六年零二月零九日，增长百分之三点五。";
        eq(VoiceResultPolicy.fromSetting(2).apply(datedRatio,false,converter),
                "2026年2月9日，增长3.5%。","explicit ratio and spoken zeros keep punctuated sentence");
        check(VoiceResultPolicy.RAW.apply(datedRatio,true,converter)==datedRatio,
                "raw policy keeps the exact date and ratio wording");
        String malformedRatio="规格是百分之三点五公斤，编号X_二〇二六年二月九日。";
        eq(VoiceNumberFormat.apply(malformedRatio),malformedRatio,
                "conflicting quantity and structured date stay unchanged");
        eq(VoiceNumberFormat.apply("序列号为〇〇四五，备件二十个。"),
                "序列号为0045，备件20个。","identifier zeros and separate quantity");
        eq(VoiceNumberFormat.apply("仓库里有两百零七个零件，缺口为零点五毫米。"),
                "仓库里有207个零件，缺口为0.5毫米。","standalone zero preserves nouns; zero decimal is explicit");
        eq(VoiceNumberFormat.apply("它值一亿零五万元，另付十二点五元。"),
                "它值100050000元，另付12.5元。","large unit and decimal");
        eq(VoiceNumberFormat.apply("包裹十二千克，样品两千零六克。"),
                "包裹12千克，样品2006克。","preserve kilogram and gram units");
        eq(VoiceNumberFormat.apply("编号 A_三米；旧值-负三摄氏度。"),
                "编号 A_三米；旧值-负三摄氏度。","keep structured tokens and ambiguous signs");
        eq(VoiceNumberFormat.apply("资料名二〇二七年六月六日.pdf，实际日期二〇二七年六月六日。"),
                "资料名二〇二七年六月六日.pdf，实际日期2027年6月6日。","preserve date filename and convert prose");
        eq(VoiceNumberFormat.apply("版本Ｖ百分之三点二，正文中写百分之三点二。"),
                "版本Ｖ百分之三点二，正文中写3.2%。","preserve fullwidth version prefix");
        eq(VoiceNumberFormat.apply("截止二〇二七年六月六日9点，版本是百分之五-v1，实际提高百分之五。"),
                "截止2027年6月6日9点，版本是百分之五-v1，实际提高5%。","keep date next to clock and protect percent suffix");
        eq(VoiceNumberFormat.apply("培训日期为二〇二七年六月六日-8日。允许误差百分之零点一-0.5%。"),
                "培训日期为2027年6月6日-8日。允许误差0.1%-0.5%。","convert both lower bounds in prose ranges");
        eq(VoiceNumberFormat.apply("文件名是二〇二七年六月六日-8日.txt。文件名百分之五-8%.tsv。"),
                "文件名是二〇二七年六月六日-8日.txt。文件名百分之五-8%.tsv。","preserve ranges inside filenames");
        eq(VoiceNumberFormat.apply("查询参数是二〇二七年六月六日?key=done。下次 sync 定在二〇二七年二月十号?OK, then."),
                "查询参数是二〇二七年六月六日?key=done。下次 sync 定在2027年2月10号?OK, then.","distinguish query from punctuation");
        eq(VoiceNumberFormat.apply("每一个袋子里只能装一个杯子。"),"每一个袋子里只能装1个杯子。","distributive and quota");
        eq(VoiceNumberFormat.apply("上一件退了，现在只补寄一件。"),"上一件退了，现在只补寄1件。","prior item and replacement");
        eq(VoiceNumberFormat.apply("柜台上一个样品，橱窗里三个。"),"柜台上1个样品，橱窗里3个。","position and counts");
        eq(VoiceNumberFormat.apply("门前一个花盆，窗边两个。"),"门前1个花盆，窗边2个。","in front of a location");
        eq(VoiceNumberFormat.apply("目前一个空座，等会儿还能腾出两个。"),"目前1个空座，等会儿还能腾出2个。","current count");
        eq(VoiceNumberFormat.apply("还剩下一个半小时。"),"还剩下1个半小时。","remaining duration");
        eq(VoiceNumberFormat.apply("吃完饭后一个小时再来找我"),"吃完饭后1个小时再来找我","elapsed time");
        eq(VoiceNumberFormat.apply("一个接一个进来，屋里还剩下一个空位。"),"一个接一个进来，屋里还剩下1个空位。","linked classifiers");
        eq(VoiceNumberFormat.apply("一件一件地核对，剩下一件。"),"一件一件地核对，剩下1件。","repeated classifiers");
        eq(VoiceNumberFormat.apply("下一个窗口只剩下一个号。"),"下一个窗口只剩下1个号。","next and remaining");
        eq(VoiceNumberFormat.apply("每十一个，核实。"),"每11个，核实。","keep eleven intact");
        eq(VoiceNumberFormat.apply("每 一件都检查，另加一件。"),"每 一件都检查，另加1件。","classifier after a space");
        eq(VoiceNumberFormat.apply("一个也别落下。"),"一个也别落下。","negative idiom");
        eq(VoiceNumberFormat.apply("红色的一个，蓝色的两个，共计三个。"),"红色的1个，蓝色的2个，共计3个。","classifier boundary 1");
        eq(VoiceNumberFormat.apply("限开一个个人账户、两个企业账户。"),"限开1个个人账户、2个企业账户。","classifier boundary 2");
        eq(VoiceNumberFormat.apply("仓库里破损的一件，合格的五件，共六件。"),"仓库里破损的1件，合格的5件，共6件。","classifier boundary 3");
        eq(VoiceNumberFormat.apply("每人可领一个个性徽章和两个普通徽章。"),"每人可领1个个性徽章和2个普通徽章。","classifier boundary 4");
        eq(VoiceNumberFormat.apply("这一个个孩子笑得多开心。"),"这一个个孩子笑得多开心。","classifier boundary 5");
        eq(VoiceNumberFormat.apply("同一个人只能领取一个名额。"),"同一个人只能领取1个名额。","classifier boundary 6");
        eq(VoiceNumberFormat.apply("展厅只剩下一个座位。"),"展厅只剩下1个座位。","classifier boundary 7");
        eq(VoiceNumberFormat.apply("每一个名额都要核对。"),"每一个名额都要核对。","classifier boundary 8");
        eq(VoiceNumberFormat.apply("这一件比上一件便宜。"),"这一件比上一件便宜。","classifier boundary 9");
        eq(VoiceNumberFormat.apply("一个个地检查，发现一件次品。"),"一个个地检查，发现1件次品。","classifier boundary 10");
        eq(VoiceNumberFormat.apply("库里还缺一件件号以甲开头的备件。"),"库里还缺1件件号以甲开头的备件。","count or verb 1");
        eq(VoiceNumberFormat.apply("核对下来，只有一件件数标错的快递。"),"核对下来，只有1件件数标错的快递。","count or verb 2");
        eq(VoiceNumberFormat.apply("工人把包裹一件件数清，发现还差一件。"),"工人把包裹一件件数清，发现还差1件。","count or verb 3");
        eq(VoiceNumberFormat.apply("请把衣服一件件数完。"),"请把衣服一件件数完。","count or verb 4");
        eq(VoiceNumberFormat.apply("把清单上的物品一件件数。"),"把清单上的物品一件件数。","count or verb 5");
        eq(VoiceNumberFormat.apply("只寄出一件件号有误的包裹。"),"只寄出1件件号有误的包裹。","count or verb 6");
        eq(VoiceNumberFormat.apply("逐一检查，只发现一件件数不符的货物。"),"逐一检查，只发现1件件数不符的货物。","count or verb 7");
        eq(VoiceNumberFormat.apply("货架上有十一件件号相同的产品。"),"货架上有11件件号相同的产品。","count or verb 8");
        eq(VoiceNumberFormat.apply("那是一个熟悉的声音。"),"那是一个熟悉的声音。","description or quantity 1");
        eq(VoiceNumberFormat.apply("这是一件好事。"),"这是一件好事。","description or quantity 2");
        eq(VoiceNumberFormat.apply("春游是一个美好的回忆。"),"春游是一个美好的回忆。","description or quantity 3");
        eq(VoiceNumberFormat.apply("她想一个人坐车。"),"她想一个人坐车。","description or quantity 4");
        eq(VoiceNumberFormat.apply("习惯一个人走夜路。"),"习惯一个人走夜路。","description or quantity 5");
        eq(VoiceNumberFormat.apply("一个人的时候先关门。"),"一个人的时候先关门。","description or quantity 6");
        eq(VoiceNumberFormat.apply("我是一个人来的，带了一个袋子。"),"我是一个人来的，带了1个袋子。","description or quantity 7");
        eq(VoiceNumberFormat.apply("我喜欢一个人读书。"),"我喜欢一个人读书。","description or quantity 8");
        eq(VoiceNumberFormat.apply("请确认总数是一个。"),"请确认总数是1个。","description or quantity 9");
        eq(VoiceNumberFormat.apply("这次活动总计一个人次。"),"这次活动总计1个人次。","description or quantity 10");
        eq(VoiceNumberFormat.apply("这是一个小时的配额。"),"这是1个小时的配额。","description or quantity 11");
        eq(VoiceNumberFormat.apply("那是一个月的库存。"),"那是1个月的库存。","description or quantity 12");
        eq(VoiceNumberFormat.apply("这是一个还是两个？"),"这是1个还是2个？","description or quantity 13");
        eq(VoiceNumberFormat.apply("这里能住十一个人。"),"这里能住11个人。","description or quantity 14");
        eq(VoiceNumberFormat.apply("剩下一个人份的材料。"),"剩下1个人份的材料。","description or quantity 15");
        eq(VoiceNumberFormat.apply("当日只收一件。"),"当日只收1件。","description or quantity 16");
        eq(VoiceNumberFormat.apply("另有一个疑问，出发前能解决吗？"),"另有一个疑问，出发前能解决吗？","topic or count 1");
        eq(VoiceNumberFormat.apply("我发现了一个变化。"),"我发现了一个变化。","topic or count 2");
        eq(VoiceNumberFormat.apply("能不能换一个角度看？"),"能不能换一个角度看？","topic or count 3");
        eq(VoiceNumberFormat.apply("她想到一个办法，但还需要一个人。"),"她想到一个办法，但还需要1个人。","topic or count 4");
        eq(VoiceNumberFormat.apply("能不能商量一件事？"),"能不能商量一件事？","topic or count 5");
        eq(VoiceNumberFormat.apply("他一个劲儿地摆手。"),"他一个劲儿地摆手。","topic or count 6");
        eq(VoiceNumberFormat.apply("她一个不小心弄洒了水。"),"她一个不小心弄洒了水。","topic or count 7");
        eq(VoiceNumberFormat.apply("我有\t一个 问题啊。"),"我有\t一个 问题啊。","topic or count 8");
        eq(VoiceNumberFormat.apply("我有一个建议，限领一件外套。"),"我有一个建议，限领1件外套。","topic or count 9");
        eq(VoiceNumberFormat.apply("他们总计提出了一个问题和两条建议。"),"他们总计提出了1个问题和两条建议。","topic or count 10");
        eq(VoiceNumberFormat.apply("提一个问题就够了。"),"提1个问题就够了。","topic or count 11");
        eq(VoiceNumberFormat.apply("我有一个问题清单。"),"我有1个问题清单。","topic or count 12");
        eq(VoiceNumberFormat.apply("我打算问十一个问题。"),"我打算问11个问题。","topic or count 13");
        eq(VoiceNumberFormat.apply("你有一个问题还是两个问题？"),"你有1个问题还是2个问题？","topic or count 14");
        eq(VoiceNumberFormat.apply("能不能只问一个问题？"),"能不能只问1个问题？","topic or count 15");
        eq(VoiceNumberFormat.apply("不能多问一个问题。"),"不能多问1个问题。","topic or count 16");
        String ambiguous="一点点，下午三点五分，一百二个，一万二个，二〇二三年二月二十九日，编号为零九号，型号A三米，001个";
        eq(VoiceNumberFormat.apply(ambiguous),ambiguous,"preserve time, shorthand, invalid dates and ambiguous identifiers");
        eq(VoiceNumberFormat.apply("他说等一等。已经看过了吗？"),"他说等一等。已经看过了吗？",
                "preserve recognized punctuation and ordinary prose");
        VoiceResultPolicy captured=VoiceResultPolicy.MATH_SYMBOLS;VoiceResultPolicy nextRecording=VoiceResultPolicy.RAW;
        eq(captured.apply(raw,true,converter),"√≥α","changing a later recording's choice cannot mutate captured policy");eq(nextRecording.apply(raw,true,converter),raw,"new raw policy is independent");
    }
    public static void main(String[] args){catalog();scroll();voice();System.out.println("PASS "+checks+" direct production catalog/scroll/voice-policy checks; Android rendering and ASR NOT RUN.");}
}
