#!/usr/bin/env python3
"""Builds SFA Michroma Bold from Michroma Regular (OFL).

No thickened outline: every stem and bar edge of Michroma gets a new position, the remaining contour points follow between
the edges that were set (as in a variable font, method IUP). Diagonals are set anew with the same nodes. Corners stay sharp, the order
of points is that of Michroma. Michroma alone is the source of all contours; stroke weights and widths are measures (cap height 1536).
Construction as in the game font instead of Michroma: 1 (without foot), M, Q, R, r, t, ß.
Spacing: from the character widths of the game fonts FONT2-4.AAF, smoothed by side shape (straight, round, diagonal, open).

Usage (in the root of the repository): build_sfa_michroma.py [TARGET.ttf]   (without gamefiles/cd1-data the side bearings given here apply)
"""
import math
import struct
import sys
from pathlib import Path

from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.subset import Options, Subsetter
from fontTools.ttLib import TTFont

REPO = Path(__file__).resolve().parents[2]
SOURCE = REPO / 'Remaster/fonts/michroma/michroma-regular.ttf'
TARGET = REPO / 'Remaster/fonts/sfa-michroma/sfa-michroma-bold.ttf'
CAP, XH = 1536, 1090
ACCENT_GAP = 142                      # lower edge of the accents above the x-height


# ---- edges: glyph -> (x {old: new}, y {old: new}, single points {(x, y): (x, y)}); new x count from the left edge 0 ----
def p(x, y, pts=None):
    return x, y, pts or {}


ROUND_Y = {-32: -24, 134: 376, 1402: 1162, 1568: 1560}
FIG_Y = {-32: -20, 134: 336, 1402: 1206, 1568: 1556}
LOW_Y = {-22: -26, 138: 280, 1014: 814, 1174: 1118, 1152: XH, 0: 0, 1536: CAP}
EDGES = {
    'B': p({192: 0, 384: 466, 1728: 1408, 1792: 1474, 1920: 1868, 1984: 1928}, {0: 0, 160: 368, 736: 622, 896: 930, 1376: 1172, 1536: CAP},
           {(1664, 832): (1700, 784)}),
    'C': p({128: 0, 320: 466, 1822: 1490, 2014: 1964}, {-32: -24, 134: 372, 519: 592, 1007: 986, 1402: 1166, 1568: 1560}),
    'D': p({196: 0, 388: 460, 1887: 1566, 2079: 2026}, {0: 0, 166: 390, 1370: 1150, 1536: CAP}),
    'E': p({192: 0, 384: 460, 1645: 1638, 1700: 1700, 1728: 1710}, {0: 0, 160: 368, 704: 614, 864: 952, 1376: 1176, 1536: CAP}),
    'F': p({192: 0, 384: 468, 1583: 1566, 1640: 1624}, {0: 0, 704: 534, 864: 886, 1376: 1176, 1536: CAP}),
    'G': p({128: 0, 320: 466, 1087: 962, 1805: 1556, 1822: 1578, 1997: 2006, 2014: 2034},
           {-32: -24, 134: 356, 648: 564, 808: 870, 1077: 1004, 1402: 1166, 1568: 1560}),
    'H': p({196: 0, 388: 488, 1796: 1550, 1988: 2038}, {0: 0, 704: 556, 864: 986, 1536: CAP}),
    'I': p({192: 0, 384: 490}, {0: 0, 1536: CAP}),
    'J': p({128: 0, 320: 470, 1344: 1150, 1536: 1620}, {0: -22, 156: 378, 576: 664, 1536: CAP}),
    'L': p({192: 0, 384: 490, 1600: 1582}, {0: 0, 160: 392, 1536: CAP}),
    'O': p({128: 0, 320: 466, 1825: 1644, 2017: 2110}, ROUND_Y),
    'P': p({196: 0, 388: 468, 1724: 1374, 1916: 1842}, {0: 0, 592: 376, 758: 760, 1370: 1150, 1536: CAP}),
    'Q': p({128: 0, 320: 466, 1825: 1644, 2017: 2110}, ROUND_Y,
           {(2017, 505): (2109, 610), (1956, 202): (2107, 520), (1877, 117): (2103, 450), (2145, -93): (2294, 350),
            (2048, -212): (2144, 42), (1742, 27): (1985, 125), (1659, -7): (1870, -4), (1428, -32): (1560, -24), (1371, 134): (1330, 376),
            (1523, 142): (1440, 376), (1581, 154): (1497, 380), (1107, 525): (985, 650), (1204, 644): (1135, 958),
            (1731, 231): (1640, 693), (1788, 294): (1643, 706), (1825, 538): (1644, 725)}),
    'R': p({196: 0, 388: 468, 1724: 1444, 1916: 1912}, {0: 0, 621: 386, 787: 774, 1370: 1152, 1536: CAP}),
    'S': p({133: 0, 325: 462, 1797: 1310, 1827: 1424, 1989: 1826, 2019: 1880},
           {-32: -22, 134: 336, 509: 510, 702: 588, 710: 600, 873: 960, 881: 972, 1077: 1054, 1402: 1206, 1568: 1560}),
    'T': p({94: 0, 862: 684, 1054: 1174, 1822: 1858}, {0: 0, 1376: 1146, 1536: CAP}),
    'U': p({136: 0, 328: 468, 1792: 1524, 1984: 1992}, {-32: -22, 134: 376, 1536: CAP}),
    # digits
    'zero': p({128: 0, 320: 466, 1628: 1460, 1820: 1928}, {-32: -20, 134: 382, 1402: 1154, 1568: 1556}),
    'two': p({166: 0, 1637: 1386, 1829: 1826, 1768: 1854}, {0: 0, 160: 352, 686: 528, 847: 880, 1402: 1212, 1568: 1556},
             {(166, 1132): (0, 966), (358, 1132): (452, 966), (358, 1228): (452, 1060), (358, 371): (526, None), (358, 160): (526, None),
              (358, 471): (526, None)}),
    'three': p({132: 0, 324: 448, 1624: 1368, 1816: 1836, 815: 716}, {-32: -20, 134: 342, 716: 614, 877: 950, 1402: 1206, 1568: 1556},
               {(132, 444): (0, 554), (324, 444): (448, 554), (132, 1132): (0, 1000), (324, 1132): (448, 1000),
                (1816, 1132): (1806, None), (1816, 1263): (1806, None), (1816, 977): (1806, None), (1624, 1132): (1336, None),
                (1624, 1228): (1336, None), (1624, 1051): (1336, None), (1607, 796): (1650, 784)}),
    'five': p({203: 60, 395: 470, 177: 0, 369: 450, 1628: 1388, 1820: 1840, 1752: 1768},
              {-32: -20, 134: 326, 816: 718, 977: 1050, 1376: 1210, 1536: CAP},
              {(203, 735): (60, 608), (395, 873): (470, 912), (430, 735): (478, 608), (470, 785): (520, 690), (177, 444): (0, 476),
               (369, 444): (450, 476)}),
    'six': p({155: 0, 347: 450, 1647: 1346, 1839: 1804, 1613: 1330, 1805: 1808},
             {-32: -20, 134: 336, 716: 648, 877: 992, 1132: 1106, 1402: 1206, 1568: 1556}, {(155, 1122): (0, None), (347, 1122): (450, None)}),
    'eight': p({132: 0, 324: 448, 1624: 1356, 1816: 1802}, {-32: -20, 134: 334, 716: 608, 877: 946, 1402: 1208, 1568: 1556},
               {(341, 796): (186, 784), (1607, 796): (1616, 784), (132, 1132): (22, None), (132, 977): (22, None), (132, 1263): (22, None),
                (1816, 1132): (1780, None), (1816, 977): (1780, None), (1816, 1263): (1780, None), (324, 1132): (470, None),
                (324, 1228): (470, None), (324, 1051): (470, None), (1624, 1132): (1332, None), (1624, 1228): (1332, None),
                (1624, 1051): (1332, None)}),
    'nine': p({132: 0, 324: 454, 1624: 1368, 1816: 1822, 157: 20, 349: 478},
              {-32: -20, 134: 334, 404: 440, 659: 542, 820: 886, 1402: 1208, 1568: 1556}),
    # lower case
    'a': p({129: 0, 321: 410, 177: 46, 369: 454, 1244: 1056, 1436: 1468},
           {-22: -26, 0: 0, 134: 236, 507: 458, 513: 462, 669: 690, 842: 748, 1014: 860, 1174: 1118}),
    'b': p({132: 0, 324: 408, 1350: 1126, 1542: 1536}, LOW_Y),
    'c': p({96: 0, 288: 408, 1291: 1084, 1475: 1488}, {**LOW_Y, 384: 440, 789: 648}),
    'd': p({96: 0, 288: 408, 1314: 1126, 1506: 1534}, LOW_Y),
    'e': p({96: 0, 289: 408, 1263: 1066, 1268: 1066, 1447: 1474}, {-22: -28, 138: 232, 342: 348, 523: 456, 674: 680, 1014: 866, 1174: 1120}),
    'f': p({128: 0, 320: 210, 512: 618, 1056: 1018}, {0: 0, 1006: 798, 1152: XH, 1452: 1274, 1608: 1566}),
    'g': p({100: 0, 292: 408, 153: 30, 345: 438, 1288: 1126, 1480: 1536},
           {-439: -496, -279: -214, -137: -98, 9: 18, 169: 322, 1014: 814, 1174: 1118, 1152: XH}),
    'h': p({132: 0, 324: 408, 1284: 1068, 1477: 1476}, LOW_Y),
    'l': p({192: 0, 384: 408}, {0: 0, 1536: CAP}),
    'm': p({132: 0, 324: 408, 1145: 984, 1336: 1393, 1337: 1394, 2157: 1968, 2349: 2378}, {0: 0, 1024: 812, 1184: 1118, 1152: XH},
           {(1283, 966): (1334, 962)}),
    'n': p({132: 0, 324: 408, 1284: 1070, 1477: 1478}, LOW_Y),
    'o': p({96: 0, 288: 408, 1314: 1134, 1506: 1542}, LOW_Y),
    'p': p({132: 0, 324: 408, 1350: 1126, 1542: 1536}, {**LOW_Y, -384: -454}),
    'q': p({96: 0, 288: 408, 1314: 1126, 1506: 1536}, {**LOW_Y, -384: -454}),
    's': p({138: 0, 322: 414, 326: 414, 1254: 1044, 1273: 1092, 1438: 1452, 1461: 1502},
           {-22: -28, 138: 226, 334: 348, 520: 408, 525: 414, 679: 696, 683: 700, 829: 780, 1014: 864, 1174: 1118}, {(1273, 336): (1092, 336)}),
    'u': p({124: 0, 317: 408, 1277: 1068, 1469: 1478}, LOW_Y),
    'y': p({}, {}, {(308, -384): (250, -490), (308, -224): (250, -198), (411, -224): (340, -198), (546, -215): (440, -198),
                    (637, -174): (520, -170), (710, -82): (552, -80), (750, 0): (588, 0), (686, 0): (487, 0), (46, 1152): (0, XH),
                    (266, 1152): (440, XH), (814, 143): (766, 330), (1275, 1152): (1102, XH), (1500, 1152): (1552, XH), (916, -64): (985, -115),
                    (877, -145): (930, -230), (794, -265): (830, -390), (669, -345): (680, -490), (467, -384): (430, -490)}),
    'ae': p({128: 0, 192: 46, 320: 400, 384: 440, 1280: 1040, 1472: 1430, 2432: 2080, 2624: 2480},
            {-32: -26, -36: -28, 128: 234, 337: 348, 522: 458, 539: 456, 673: 680, 693: 690, 807: 748, 1016: 864, 1176: 1118}, {(2608, 539): (2480, None)}),
    'oe': p({128: 0, 320: 408, 1344: 1080, 1536: 1480, 2496: 2130, 2672: 2530, 2688: 2530},
            {-32: -26, -33: -28, 128: 240, 320: 348, 512: 456, 640: 680, 960: 860, 1120: 1118}),
    'AE': p({1472: 1230, 1664: 1690, 2880: 2850, 2944: 2920}, {0: 0, 160: 368, 704: 614, 864: 952, 1376: 1176, 1536: CAP},
            {(0, 0): (0, 0), (1408, 1536): (1010, CAP), (582, 352): (724, 260), (256, 0): (560, 0), (1472, 352): (1230, 260),
             (704, 512): (906, 596), (1472, 512): (1230, 596), (1472, 1376): (1230, 1150)}),
    'OE': p({131: 0, 320: 466, 1920: 1580, 2112: 2030, 3392: 3190, 3456: 3260},
            {-32: -24, 0: 0, 128: 376, 160: 376, 704: 614, 864: 952, 1404: 1162, 1376: 1162, 1565: 1560, 1536: CAP}),
    # signs
    'question': p({218: 0, 410: 410, 684: 446, 876: 940, 1465: 1104, 1657: 1552},
                  {0: 0, 192: 408, 321: 540, 736: 650, 895: 988, 1122: 985, 1408: 1240, 1568: 1558}),
    'questiondown': p({218: 0, 410: 448, 999: 612, 1191: 1106, 1465: 1142, 1657: 1552},
                      {-357: -468, -197: -150, 89: 105, 316: 102, 475: 440, 890: 550, 1019: 682, 1211: 1090}),
    'parenleft': p({128: 0, 320: 414, 640: 750}, {-232: -148, -72: 146, 1432: 1294, 1592: 1588}),
    'bracketleft': p({128: 0, 320: 414, 704: 750}, {-202: -148, -42: 146, 1432: 1294, 1592: 1588}),
    'bracketright': p({128: 0, 512: 336, 704: 750}, {-202: -148, -42: 146, 1432: 1294, 1592: 1588}),
    'braceleft': p({128: 0, 320: 320, 510: 730, 832: 1040}, {-232: -148, -72: 136, 600: 550, 760: 830, 1432: 1304, 1592: 1588},
                   {(384, 680): (540, 690)}),
    'braceright': p({128: 0, 450: 310, 640: 720, 832: 1040}, {-232: -148, -72: 136, 600: 550, 760: 830, 1432: 1304, 1592: 1588},
                    {(576, 680): (500, 690)}),
    'bar': p({128: 0, 320: 300}, {-128: -148, 1600: 1588}),
    'plus': p({156: 0, 604: 440, 796: 740, 1244: 1180}, {169: 120, 633: 566, 793: 866, 1257: 1312}),
    'hyphen': p({128: 0, 896: 860}, {512: 440, 672: 740}),
    'endash': p({128: 0, 960: 1100}, {512: 440, 672: 740}),
    'emdash': p({0: 0, 1088: 1700}, {512: 440, 672: 740}),
    'underscore': p({0: 0, 1088: 1200}, {-160: -290, 0: 0}),
    'equal': p({197: 0, 1203: 1180}, {460: 330, 620: 610, 893: 822, 1053: 1102}),
    'period': p({128: 0, 320: 490}, {0: 0, 192: 408}),
    'periodcentered': p({128: 0, 320: 490}, {704: 564, 896: 972}),
    'colon': p({128: 0, 320: 490}, {192: 0, 384: 408, 768: 682, 960: XH}),
    'dollar': p({133: 0, 325: 462, 1006: 800, 1168: 1080, 1797: 1310, 1827: 1424, 1989: 1826, 2019: 1880},
                {-228: -250, -32: -22, 134: 336, 509: 510, 702: 588, 704: 591, 706: 595, 710: 600, 873: 960, 876: 966, 878: 969, 881: 972,
                 1077: 1054, 1402: 1206, 1568: 1560, 1754: 1790}),
    'sterling': p({64: 0, 256: 190, 448: 640, 1280: 1290, 1344: 1240, 1472: 1590, 1536: 1680},
                  {0: 0, 160: 372, 640: 590, 800: 900, 1173: 1040, 1409: 1200, 1569: 1556}),
    'degree': p({192: 0, 384: 270, 896: 550, 1088: 820}, {96: 740, 256: 980, 768: 1316, 928: 1556}),
    'percent': p({146: 0, 324: 285, 1272: 915, 1449: 1200, 2420: 2090, 2597: 2375, 3545: 3005, 3723: 3290},
                 {454: 456, 602: 706, 1421: 1310, 1568: 1560, -32: -24, 115: 226, 934: 830, 1082: 1080},
                 {(1521, 0): (1150, 0), (2225, 1536): (1854, CAP), (2417, 1536): (2140, CAP), (1713, 0): (1436, 0)}),
}
_AMP = """1028,-32:940,-16 884,-32:790,-16 617,-28:480,-12 391,14:240,40 222,125:80,150 128,338:0,330 128,512:0,490 128,651:0,640
232,834:100,810 396,932:240,880 484,942:330,905 403,983:235,960 311,1129:166,1080 320,1244:168,1225 330,1376:175,1390 454,1516:300,1545
668,1569:520,1553 814,1569:680,1553 1066,1569:900,1553 1066,1568:902,1553 1204,1568:1040,1553 1410,1568:1270,1553 1681,1535:1530,1525
1838,1432:1670,1440 1904,1223:1726,1270 1904,1047:1726,1110 1712,1047:1290,1110 1712,1180:1290,1150 1678,1326:1270,1190 1574,1389:1215,1210
1372,1402:1110,1212 1204,1402:1000,1212 782,1402:760,1212 658,1402:700,1212 522,1343:648,1195 512,1239:640,1150 504,1153:636,1105
578,1058:655,1048 684,1004:710,1022 1809,435:1478,646 1818,496:1482,690 1825,651:1484,745 1825,748:1484,790 1825,788:1484,842 2017,748:1870,800
2017,624:1870,690 2002,425:1850,520 1985,346:1822,440 2302,186:2230,252 2227,42:2100,-12 1929,190:1745,152 1880,101:1690,70 1711,5:1540,2
1455,-32:1350,-16 1274,-32:1180,-16 320,515:436,490 320,373:436,420 401,216:470,350 571,148:560,328 840,134:700,326 1028,134:820,326
1274,134:1150,326 1412,134:1240,326 1604,152:1320,328 1727,212:1366,332 1761,274:1390,338 640,833:640,676 485,833:520,676 320,673:436,600"""
EDGES['ampersand'] = p({}, {}, {tuple(map(int, a.split(','))): tuple(map(int, b.split(',')))
                                for a, b in (t.split(':') for t in _AMP.split())})

# ---- straight glyphs: the same nodes as in Michroma, set anew (order as there) ----
STRAIGHT = {
    'A': [[(0, 0), (810, CAP), (1532, CAP), (2342, 0), (1808, 0), (1672, 260), (668, 260), (534, 0)], [(830, 596), (1512, 596), (1171, 1262)]],
    'K': [[(0, 0), (0, CAP), (468, CAP), (468, 980), (722, 980), (1320, CAP), (2034, CAP), (1159, 784), (2123, 0), (1413, 0), (723, 590),
           (468, 590), (468, 0)]],
    'M': [[(0, 0), (0, CAP), (848, CAP), (1303, 543), (1758, CAP), (2606, CAP), (2606, 0), (2148, 0), (2148, 1290), (1592, 0), (1014, 0),
           (458, 1290), (458, 0)]],
    'N': [[(0, 0), (0, CAP), (822, CAP), (1666, 330), (1668, 330), (1668, CAP), (2138, CAP), (2138, 0), (1322, 0), (470, 1217), (468, 1217),
           (468, 0)]],
    'V': [[(762, 0), (0, CAP), (514, CAP), (1113, 330), (1712, CAP), (2226, CAP), (1464, 0)]],
    'W': [[(578, 0), (0, CAP), (476, CAP), (930, 285), (1268, CAP), (1964, CAP), (2302, 285), (2756, CAP), (3232, CAP), (2654, 0), (1864, 0),
           (1616, 1130), (1368, 0)]],
    'X': [[(0, 0), (782, 779), (62, CAP), (704, CAP), (1166, 1010), (1628, CAP), (2270, CAP), (1550, 779), (2332, 0), (1660, 0), (1166, 548),
           (672, 0)]],
    'Y': [[(858, 0), (858, 566), (0, CAP), (620, CAP), (1102, 944), (1584, CAP), (2204, CAP), (1346, 566), (1346, 0)]],
    'Z': [[(0, 0), (0, 368), (1096, 1160), (28, 1160), (28, CAP), (1868, CAP), (1868, 1180), (745, 376), (1900, 376), (1900, 0)]],
    'k': [[(0, 0), (0, CAP), (408, CAP), (408, 654), (867, XH), (1412, XH), (849, 584), (1490, 0), (950, 0), (408, 520), (408, 0)]],
    'v': [[(537, 0), (0, XH), (460, XH), (799, 316), (801, 316), (1140, XH), (1600, XH), (1063, 0)]],
    'w': [[(403, 0), (0, XH), (428, XH), (678, 315), (680, 315), (968, XH), (1368, XH), (1656, 315), (1658, 315), (1908, XH), (2336, XH),
           (1933, 0), (1390, 0), (1169, 640), (1167, 640), (946, 0)]],
    'x': [[(0, 0), (477, 569), (17, XH), (557, XH), (785, 800), (1010, XH), (1545, XH), (1093, 569), (1574, 0), (1052, 0), (784, 386), (504, 0)]],
    'z': [[(0, 0), (0, 276), (706, 814), (48, 814), (48, XH), (1300, XH), (1300, 798), (616, 284), (1324, 284), (1324, 0)]],
    'four': [[(1226, 0), (1226, 286), (0, 286), (0, 790), (900, CAP), (1670, CAP), (1670, 632), (1970, 632), (1970, 286), (1670, 286), (1670, 0)],
             [(350, 632), (1226, 632), (1226, 1236)]],
    'seven': [[(295, 0), (1160, 1148), (0, 1148), (0, CAP), (1754, CAP), (1754, 1172), (882, 0)]],
    'one': [[(806, 0), (806, 1200), (236, 772), (0, 1086), (598, CAP), (1290, CAP), (1290, 0)]],
    'slash': [[(0, 0), (704, CAP), (1000, CAP), (296, 0)]],
    'backslash': [[(704, 0), (0, CAP), (296, CAP), (1000, 0)]],
    'exclam': [[(70, 580), (0, CAP), (490, CAP), (420, 580)], [(0, 0), (0, 408), (490, 408), (490, 0)]],
    'exclamdown': [[(70, 510), (420, 510), (490, -446), (0, -446)], [(0, XH), (490, XH), (490, 682), (0, 682)]],
    'comma': [[(0, -280), (100, 408), (570, 408), (330, -280)]],
    'semicolon': [[(80, 682), (80, XH), (570, XH), (570, 682)], [(0, -280), (100, 408), (570, 408), (330, -280)]],
    'quotesingle': [[(60, 990), (0, CAP), (380, CAP), (320, 990)]],
    'quotedbl': [[(610, 990), (550, CAP), (930, CAP), (870, 990)], [(60, 990), (0, CAP), (380, CAP), (320, 990)]],
    'less': [[(980, 80), (0, 610), (0, 1054), (980, 1584), (980, 1180), (390, 832), (980, 484)]],
    'greater': [[(0, 80), (0, 484), (590, 832), (0, 1180), (0, 1584), (980, 1054), (980, 610)]],
    'asciicircum': [[(210, 850), (0, 1010), (390, CAP), (810, CAP), (1200, 1010), (990, 850), (600, 1250)]],
    'guillemotleft': [[(1250, 90), (680, 480), (680, 736), (1250, 1126), (1410, 910), (1010, 608), (1410, 306)],
                      [(570, 90), (0, 480), (0, 736), (570, 1126), (730, 910), (330, 608), (730, 306)]],
    'dotlessi': [[(0, 0), (0, XH), (408, XH), (408, 0)]],
    'uni0307': [[(0, 1232), (0, CAP), (408, CAP), (408, 1232)]],
    'uni0308': [[(500, 1232), (500, 1510), (840, 1510), (840, 1232)], [(0, 1232), (0, 1510), (340, 1510), (340, 1232)]],
    'gravecomb': [[(480, 1232), (0, 1440), (150, 1740), (620, 1490)]],
    'acutecomb': [[(140, 1232), (0, 1490), (470, 1740), (620, 1440)]],
    'uni0302': [[(170, 1232), (0, 1390), (300, 1720), (680, 1720), (980, 1390), (810, 1232), (490, 1510)]],
}
# ---- construction as in the game font instead of Michroma; (x, y, 0) = curve point ----
REDRAWN = {
    'R': [(0, 0), (0, CAP), (1180, CAP), (1440, CAP, 0), (1735, 1506, 0), (1868, 1412, 0), (1912, 1250, 0), (1912, 1090), (1912, 1020),
          (1912, 850, 0), (1856, 640, 0), (1700, 597), (1830, 572, 0), (1890, 450, 0), (1893, 300), (1896, 0), (1434, 0), (1432, 220),
          (1430, 330, 0), (1370, 386, 0), (1240, 386), (468, 386), (468, 0)],
    'r': [(0, 0), (0, XH), (384, XH), (384, 940), (450, 1040, 0), (610, 1118, 0), (800, 1118), (1010, 1118, 0), (1190, 1064, 0),
          (1264, 930, 0), (1264, 720), (1264, 606), (850, 606), (850, 690), (850, 770, 0), (800, 812, 0), (690, 812), (560, 812, 0),
          (408, 770, 0), (408, 650, 0), (408, 560), (408, 0)],
    't': [(214, XH), (214, 1342), (622, 1342), (622, XH), (1266, XH), (1266, 798), (622, 798), (622, 430), (622, 330, 0), (668, 296, 0),
          (770, 296), (876, 296, 0), (918, 330, 0), (918, 430), (918, 466), (1318, 466), (1318, 220, 0), (1250, 62, 0), (1080, -28, 0),
          (800, -28), (540, -28, 0), (330, 14, 0), (214, 150, 0), (214, 370), (214, 798), (0, 798), (0, XH)],
    'germandbls': [(0, 0), (0, 1100), (0, 1370, 0), (160, 1566, 0), (500, 1566), (940, 1566), (1230, 1566, 0), (1446, 1480, 0), (1446, 1240),
                   (1446, 1060, 0), (1390, 950, 0), (1250, 922), (1470, 890, 0), (1584, 740, 0), (1584, 460), (1584, 140, 0),
                   (1430, -20, 0), (1100, -20), (980, -20), (680, -20, 0), (512, 80, 0), (512, 350), (512, 428), (892, 428), (892, 380),
                   (892, 300, 0), (970, 300), (1070, 300), (1176, 300, 0), (1176, 450), (1176, 510), (1176, 680, 0), (1110, 770, 0),
                   (930, 770), (600, 770), (600, 1062), (880, 1062), (1046, 1062, 0), (1046, 1160), (1046, 1190), (1046, 1275, 0),
                   (900, 1275), (560, 1275), (408, 1275, 0), (408, 1100), (408, 0)],
}
QUOTE = [(0, 940), (100, CAP), (560, CAP), (330, 940)]           # slant of the Michroma comma
STRAIGHT['quoteright'] = [QUOTE]
STRAIGHT['quoteleft'] = [QUOTE]                                   # Michroma draws both alike
STRAIGHT['quotedblright'] = [[(x + 560, y) for x, y in QUOTE], QUOTE]
STRAIGHT['quotedblleft'] = [[(x + 560, y) for x, y in QUOTE], QUOTE]
STRAIGHT['quotesinglbase'] = [[(x, y - 1128) for x, y in QUOTE]]
STRAIGHT['quotedblbase'] = [[(x + 560, y - 1128) for x, y in QUOTE], [(x, y - 1128) for x, y in QUOTE]]
# ---- others: edges shifted in parallel (mitre, sharp corners) ----
SHIFT = {'asterisk': 50, 'numbersign': 50, 'at': 28, 'copyright': 14, 'registered': 14, 'trademark': 30, 'bullet': 0, 'asciitilde': 56,
         'tildecomb': 40, 'uni0327': 40}

# side shape per glyph (left, right): s straight, r round, d diagonal, o open; otherwise s
SIDES = {}
for chars, lr in (('BDbp', 'sr'), ('P', 'sr'), ('CGce', 'ro'), ('G', 'rs'), ('OQo', 'rr'), ('SsaO', 'rr'), ('a', 'rs'), ('dgq', 'rs'), ('AVWXYvwxy', 'dd'),
                  ('Kk', 'sd'), ('EFLrf', 'so'), ('T', 'oo'), ('t', 'oo'), ('R', 'ss'), ('J', 'os'), ('Zz', 'oo'), ('0235689', 'rr'), ('4', 'do'), ('7', 'oo'), ('1', 'ds')):
    for c in chars:
        SIDES[c] = lr
BEARING = {'s': 92, 'r': 76, 'd': 30, 'o': 60}                    # fallback values without game data


def iup(old, new):
    """Let the coordinates of a contour that were not set follow between those that were (like TrueType IUP)."""
    n = len(old)
    touched = [i for i in range(n) if new[i] is not None]
    if not touched:
        return None
    out = list(new)
    for k, a in enumerate(touched):
        b = touched[(k + 1) % len(touched)]
        i = (a + 1) % n
        lo, hi = (a, b) if old[a] <= old[b] else (b, a)
        while i != b:
            v = old[i]
            if v <= old[lo]:
                out[i] = v + new[lo] - old[lo]
            elif v >= old[hi]:
                out[i] = v + new[hi] - old[hi]
            else:
                out[i] = new[lo] + (v - old[lo]) * (new[hi] - new[lo]) / (old[hi] - old[lo])
            i = (i + 1) % n
            if len(touched) == 1 and i == a:
                break
    return out


def shifted(contour, d):
    """Edges outwards by d, nodes at the intersection of the neighbouring edges (mitre, limited)."""
    n, out = len(contour), []
    for i in range(n):
        (x0, y0), (x1, y1), (x2, y2) = contour[i - 1][:2], contour[i][:2], contour[(i + 1) % n][:2]
        a, b = math.hypot(x1 - x0, y1 - y0), math.hypot(x2 - x1, y2 - y1)
        n1, n2 = (-(y1 - y0) / a, (x1 - x0) / a), (-(y2 - y1) / b, (x2 - x1) / b)
        k = d / max(0.3, 1 + n1[0] * n2[0] + n1[1] * n2[1])
        out.append((x1 + (n1[0] + n2[0]) * k, y1 + (n1[1] + n2[1]) * k, contour[i][2]))
    return out


def contours_of(glyf, name):
    coords, ends, flags = glyf[name].getCoordinates(glyf)
    out, s = [], 0
    for e in ends:
        out.append([(x, y, f & 1) for (x, y), f in zip(coords[s:e + 1], flags[s:e + 1])])
        s = e + 1
    return out


def bold(glyf, name):
    new = [(q[0], q[1], 0 if len(q) == 3 else 1) for q in REDRAWN.get(name, ())]
    if new and name not in EDGES:
        return [new]
    out = bold_edges(glyf, name)
    return [new] + out[1:] if new else out


def bold_edges(glyf, name):
    if name in STRAIGHT:
        src = STRAIGHT[name]
        return [[(x, y, 1) for x, y in c] for c in src]
    src = contours_of(glyf, name)
    if name in SHIFT:
        return [shifted(c, SHIFT[name]) for c in src]
    mx, my, pts = EDGES[name]
    used, out = set(), []
    for c in src:
        nx, ny = [], []
        for i, (x, y, on) in enumerate(c):
            o = pts.get((x, y), (None, None))
            used.add((x, y))
            near = (c[i - 1], c[(i + 1) % len(c)])
            # a curve point belongs to the edge only if a neighbour lies at the same position (tangent); otherwise the equal height is a coincidence
            ex, ey = on or any(q[0] == x for q in near), on or any(q[1] == y for q in near)
            nx.append(o[0] if o[0] is not None else mx.get(x) if ex else None)
            ny.append(o[1] if o[1] is not None else my.get(y) if ey else None)
        nx, ny = iup([q[0] for q in c], nx), iup([q[1] for q in c], ny)
        if nx is None or ny is None:
            raise SystemExit(f'{name}: contour without a set edge')
        out.append([(x, y, q[2]) for x, y, q in zip(nx, ny, c)])
    missing = [q for q in pts if q not in used] + [x for x in mx if x not in {q[0] for c in src for q in c}] + \
              [y for y in my if y not in {q[1] for c in src for q in c} and LOW_Y.get(y) != my[y]]
    if missing:
        raise SystemExit(f'{name}: entries without contour point: {missing}')
    return out


def make_glyph(contours):
    pen = TTGlyphPen(None)
    for c in contours:
        q = [((round(x), round(y)), on) for x, y, on in c]
        k = next(i for i, v in enumerate(q) if v[1])
        q = q[k + 1:] + q[:k + 1]                                  # ends at a contour point
        pen.moveTo(q[-1][0])
        run = []
        for pt, on in q:
            run.append(pt)
            if on:
                pen.lineTo(pt) if len(run) == 1 else pen.qCurveTo(*run)
                run = []
        pen.closePath()
    return pen.glyph()


def bounds(contours):
    xs = [q[0] for c in contours for q in c]
    return min(xs), max(xs)


def move(contours, dx, dy=0):
    return [[(x + dx, y + dy, on) for x, y, on in c] for c in contours]


def fit_bearings(ink):
    """Side bearings per side shape from the advances of the game fonts 102-104 (least squares)."""
    files = [REPO / f'gamefiles/cd1-data/FONT{k}.AAF' for k in (2, 3, 4)]
    if not all(f.exists() for f in files):
        return BEARING, 520
    import numpy as np
    keys, rows, rhs, spaces = 'srdo', [], [], []
    for f in files:
        b = f.read_bytes()
        gap, space = struct.unpack('>2H', b[6:10])
        glyph = {c: struct.unpack('>HHI', b[12 + ord(c) * 8:20 + ord(c) * 8]) for c in ink}
        w, h, o = glyph['H']
        cells = b[12 + 2048 + o:12 + 2048 + o + w * h]
        unit = CAP / max(sum(cells[x::w]) / 7 for x in range(w))
        spaces.append((space + gap) * unit)
        for c, width in ink.items():
            lr = SIDES.get(c, 'ss')
            rows.append([lr.count(k) for k in keys])
            rhs.append((glyph[c][0] + gap) * unit - width)
    sol = np.linalg.lstsq(np.array(rows, float), np.array(rhs), rcond=None)[0]
    return {k: float(v) for k, v in zip(keys, sol)}, float(np.mean(spaces))


def main():
    target = Path(sys.argv[1]) if len(sys.argv) > 1 else TARGET
    font = TTFont(SOURCE)
    glyf, cmap = font['glyf'], font.getBestCmap()
    accents = {'gravecomb', 'acutecomb', 'uni0302', 'tildecomb', 'uni0308', 'uni0327', 'uni0307'}
    done = {n: bold(glyf, n) for n in [*EDGES, *STRAIGHT, *SHIFT, *REDRAWN]}
    done = {n: move(c, -bounds(c)[0]) for n, c in done.items()}
    for left, right in (('parenleft', 'parenright'), ('guillemotleft', 'guillemotright')):   # mirrored, winding kept
        w = bounds(done[left])[1]
        done[right] = [[(w - x, y, on) for x, y, on in reversed(c)] for c in done[left]]
    done['i'] = done['dotlessi'] + done['uni0307']
    j = contours_of(glyf, 'j')
    tail = j[1]
    jx, jy = {-37: 0, 288: 180, 480: 588}, {-384: -414, -224: -132, 1152: XH}
    done['j'] = [[(x + 180, y, 1) for x, y, _ in done['uni0307'][0]],
                 [(x, y, q[2]) for x, y, q in zip(iup([q[0] for q in tail], [jx.get(q[0]) for q in tail]),
                                                  iup([q[1] for q in tail], [jy.get(q[1]) for q in tail]), tail)]]
    done['ellipsis'] = [c for k in range(3) for c in move(done['period'], k * 740)]
    # accented letters: accent centred above (below) the letter
    for code, name in cmap.items():
        g = glyf[name]
        if not g.isComposite() or code > 0xff or name in done:
            continue
        parts = [c.glyphName for c in g.components]
        if len(parts) == 1 and parts[0] in done:
            done[name] = done[parts[0]]
        if len(parts) != 2 or not all(q in done for q in parts):
            continue
        base, mark = parts
        lo, hi = bounds(done[base])
        a0, a1 = bounds(done[mark])
        if mark == 'tildecomb':
            y0 = min(q[1] for c in done[mark] for q in c)
            dy = XH + ACCENT_GAP - y0
        else:
            dy = 0
        if base[0].isupper() and mark != 'uni0327':
            dy += CAP - XH
        done[name] = done[base] + move(done[mark], (lo + hi - a0 - a1) / 2, dy)
    letters = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789'
    ink = {c: bounds(done[cmap[ord(c)]])[1] - bounds(done[cmap[ord(c)]])[0] for c in letters}
    bearing, space = fit_bearings(ink)
    print('side bearings:', {k: round(v) for k, v in bearing.items()}, 'space', round(space))

    keep = {c: n for c, n in cmap.items() if n in done and (c < 0x250 or 0x2010 <= c <= 0x2122)}
    keep.update({0x20: cmap[0x20], 0xa0: cmap[0xa0]})
    opt = Options()
    opt.layout_features, opt.hinting, opt.notdef_outline, opt.name_IDs = [], False, True, ['*']
    opt.drop_tables += ['GSUB', 'GPOS', 'GDEF', 'gasp']
    sub = Subsetter(opt)
    sub.populate(unicodes=keep)
    sub.subset(font)
    glyf, hmtx = font['glyf'], font['hmtx']
    for name in glyf.keys():
        chars = [c for c, n in keep.items() if n == name]
        if name in done and (chars or name in accents):
            c = done[name]
            lo, hi = bounds(c)
            if name in accents and not chars:
                glyf[name], hmtx[name] = make_glyph(c), (0, round(lo))
                continue
            import unicodedata
            plain = unicodedata.normalize('NFD', chr(chars[0]))[0]
            lr = SIDES.get(plain, 'ss')
            left, right = bearing[lr[0]], bearing[lr[1]]
            glyf[name] = make_glyph(move(c, left - lo))
            hmtx[name] = (round(left + hi - lo + right), round(left))
        elif name in (cmap[0x20], cmap[0xa0]):
            hmtx[name] = (round(space), 0)
    # arrows of the game fonts (there characters 0x18/0x19: page keys, scrolling), own shape in stem weight
    up = [(0, 780), (600, CAP), (1200, 780), (840, 780), (840, 0), (360, 0), (360, 780)]
    for code, name, pts in ((0x2191, 'arrowup', up), (0x2193, 'arrowdown', [(x, CAP - y) for x, y in reversed(up)])):
        glyf[name] = make_glyph(move([[(x, y, 1) for x, y in pts]], bearing['o']))
        hmtx[name] = (round(1200 + 2 * bearing['o']), round(bearing['o']))
        for t in font['cmap'].tables:
            if t.isUnicode():
                t.cmap[code] = name
    names = {0: 'Copyright 2011 The Michroma Project Authors (https://github.com/googlefonts/Michroma-font). Modified 2026: bold weight and spacing.',
             1: 'SFA Michroma', 2: 'Bold', 3: '1.000;SFAMichroma-Bold', 4: 'SFA Michroma Bold', 5: 'Version 1.000', 6: 'SFAMichroma-Bold'}
    table = font['name']
    for rec in list(table.names):
        if rec.nameID not in (0, 1, 2, 3, 4, 5, 6, 13, 14):
            table.removeNames(nameID=rec.nameID)
    for k, v in names.items():
        table.setName(v, k, 3, 1, 0x409)
    font['OS/2'].usWeightClass = 700
    font['OS/2'].fsSelection = font['OS/2'].fsSelection & ~0x41 | 0x20
    font['OS/2'].sxHeight = XH
    font['head'].macStyle = 1
    font['head'].fontRevision = 1.0
    target.parent.mkdir(parents=True, exist_ok=True)
    font.save(target)
    print(target, len(font.getBestCmap()), 'glyphs', target.stat().st_size, 'bytes')


if __name__ == '__main__':
    main()
