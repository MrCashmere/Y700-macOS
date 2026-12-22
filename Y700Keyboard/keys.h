// SPDX-License-Identifier: MIT
// macOS hardware keycodes. The foreground input method composes the text.
enum { SHIFT=200, CTRL, OPT, CMD, CAPS, LANG, HIDE, SMALL, NATIVE, GRIP, GRANT };
typedef struct { const char *base,*shift; unsigned code; double units; } Key;
#define K(k,c) {k,0,c,1}
#define S(k,s,c) {k,s,c,1}
#define W(k,c,u) {k,0,c,u}
static const Key rows[][17]={
 {W("esc",53,1.25),S("1","!",18),S("2","@",19),S("3","#",20),S("4","$",21),S("5","%",23),S("6","^",22),S("7","&",26),S("8","*",28),S("9","(",25),S("0",")",29),S("-","_",27),S("=","+",24),W("⌫",51,1.75)},
 {W("tab",48,1.5),K("Q",12),K("W",13),K("E",14),K("R",15),K("T",17),K("Y",16),K("U",32),K("I",34),K("O",31),K("P",35),S("[","{",33),S("]","}",30),{"\\","|",42,1.5}},
 {W("⇪",CAPS,1.75),K("A",0),K("S",1),K("D",2),K("F",3),K("G",5),K("H",4),K("J",38),K("K",40),K("L",37),S(";",":",41),S("'","\"",39),W("return  ↵",36,2.25)},
 {W("⇧",SHIFT,2.25),K("Z",6),K("X",7),K("C",8),K("V",9),K("B",11),K("N",45),K("M",46),S(",","<",43),S(".",">",47),S("/","?",44),W("⇧",SHIFT,1.75),K("↑",126)},
 {W("中 / 英",LANG,1.75),W("⌃",CTRL,1.1),W("⌥",OPT,1.1),W("⌘",CMD,1.25),W("空格",49,5.55),S("`","~",50),K("←",123),K("↓",125),K("→",124)}
};
#undef W
#undef K
#undef S
