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
        String ambiguous="一点点，下午三点五分，一百二个，一万二个，二〇二三年二月二十九日，编号为零九号，型号A三米，001个";
        eq(VoiceNumberFormat.apply(ambiguous),ambiguous,"preserve time, shorthand, invalid dates and ambiguous identifiers");
        eq(VoiceNumberFormat.apply("他说等一等。已经看过了吗？"),"他说等一等。已经看过了吗？",
                "preserve recognized punctuation and ordinary prose");
        VoiceResultPolicy captured=VoiceResultPolicy.MATH_SYMBOLS;VoiceResultPolicy nextRecording=VoiceResultPolicy.RAW;
        eq(captured.apply(raw,true,converter),"√≥α","changing a later recording's choice cannot mutate captured policy");eq(nextRecording.apply(raw,true,converter),raw,"new raw policy is independent");
    }
    public static void main(String[] args){catalog();scroll();voice();System.out.println("PASS "+checks+" direct production catalog/scroll/voice-policy checks; Android rendering and ASR NOT RUN.");}
}
