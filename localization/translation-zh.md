# Maze of Galious 汉化翻译清单（zh）

说明：
- 坐标为图块（tile）坐标，1 图块 = 16×16 像素；中文按全宽 16×16 渲染，每字占 1 图块。
- “保持原文”条目：咒语、作弊词、图标字母（a-h 在 tile_print 中映射为物品图标）、图形/音效集目录名，均与游戏机制或文件系统绑定，不得翻译。
- 人名译名约定：Popolon＝波波龙，Aphrodite＝阿佛洛狄忒，Galious＝加利奥斯，Pamperse＝潘珀丝，Hudnos＝哈德诺斯，Mt.Atos＝阿托斯山。

## 图片内文字

- `graphics/*/start.pcx`：标题换成「加利乌斯迷宫／魔城传说 II」，保留版权署名。没有独立标题图的 Alfonso 画风仍使用原版标题图的回退。
- `graphics/*/tiles.pcx`：六套画风状态栏的 `POPOLON`、`APHRODITE`、`VIT`、`EXP` 分别换成「波波龙」「阿佛洛狄忒」「生命」「经验」。血条、计数、图标及其他图块不变。

## 一、HUD（sources/gameaux.cpp，drawstats）

| 位置 | 英文 | 中文 |
|---|---|---|
| 1579 (x3,y3) | `CASTLE` | `城堡` |
| 1581 (x3,y3) | `WORLD %i` | `世界 %i` |
| 1544-1548 | `%.3i` ×3（箭/金币/钥匙计数） | 保持原文（纯数字） |

## 二、标题画面（sources/gamecycle.cpp）

| 行 | 英文 | 中文 |
|---|---|---|
| 393 (x13,y19) | `PUSH SPACE KEY` | `按空格键开始` |
| 395 (x2,y21) | `F10 OR 9 CHANGES GRAPHIC SET: %s` | `F10 或 9 切换图形集:%s`（%s 为目录名，保持原文） |
| 399 (x2,y22) | `F11 OR 0 CHANGES SOUND SET: %s` | `F11 或 0 切换音效集:%s`（同上） |
| 403 (x6,y23) | `PRESS K TO REDEFINE THE KEYS` | `按 K 键重新设置按键` |
| 444 (x13,y19) | `  PLAY START  ` | `  游戏开始  ` |

## 三、流程提示（gamecycle.cpp）

| 行 | 英文 | 中文 |
|---|---|---|
| 665 | ` I HAVE TAKEN WORLD %i BACK ! ` | ` 我夺回了世界 %i ! ` |
| 1184 (x16,y12) | `CASTLE !` | `城堡 !` |
| 1185 (x16,y12) | `WORLD %i !` | `世界 %i !` |
| 782 (x18,y5) | `ITEM` | `道具` |
| 840 (x6,y13) | `MAP` | `地图` |

## 四、按键重设画面（gamecycle.cpp 1288-1332）

| 行 | 英文 | 中文 |
|---|---|---|
| 1288 | `PRESS A KEY FOR UP:` | `请按 上 方向的按键:` |
| 1293 | `PRESS A KEY FOR DOWN:` | `请按 下 方向的按键:` |
| 1298 | `PRESS A KEY FOR LEFT:` | `请按 左 方向的按键:` |
| 1303 | `PRESS A KEY FOR RIGHT:` | `请按 右 方向的按键:` |
| 1308 | `PRESS A KEY FOR SWORD:` | `请按 挥剑 的按键:` |
| 1313 | `PRESS A KEY FOR WEAPON:` | `请按 副武器 的按键:` |
| 1318 | `PRESS A KEY FOR ITEM:` | `请按 道具 的按键:` |
| 1323 | `PRESS A KEY FOR PAUSE:` | `请按 暂停 的按键:` |
| 1330 | `TO GO TO THE TITLE SCREEN PRESS:  ESC` | `返回标题画面:  ESC` |
| 1331 | `TO EXIT THE GAME PRESS:   F12/APPLE+Q` | `退出游戏:  F12/APPLE+Q` |
| 1332 | `TO CHANGE THE ZOOM:         PGUP:PGDN` | `调整画面缩放:  PGUP:PGDN` |
| 1292 等 | `strupr(tmp)`（键名） | 保持原文（SDL 键名） |

## 五、游戏结束（gamecycle.cpp 1408-1418）

| 行 | 英文 | 中文 |
|---|---|---|
| 1408 | `POPOLON OUT` | `波波龙 倒下了` |
| 1412 | `APHRODITE OUT` | `阿佛洛狄忒 倒下了` |
| 1416 | `GAME OVER` | `游戏结束` |
| 1418 | `F5 CONTINUE` | `F5 继续` |

## 六、恶魔咒语（gamecycle.cpp 1606-1624）——保持原文

`YOMAR / ELOHIM / HAHAKLA / BARECHET / HEOTYMEO / LEPHA / NAWABRA / ASCHER / XYWOLEH / HAMALECH`
与 typed_word_p 输入机制绑定，必须保持拉丁字母原文。

## 七、密码画面（gamecycle.cpp STATE 14）

| 行 | 英文 | 中文 |
|---|---|---|
| 1664 (x9,y2) | `h F5 TO F9` | `h F5 至 F9`（h 为图标字，保持） |
| 1666 | `ENTER THE SECRET` | `请输入密码,` |
| 1667 | `CODE AND PRESS` | `然后按下` |
| 1668 | `RETURN KEY.` | `回车键.` |
| 1674/1680/1686 | `buf`（密码本身） | 保持原文（密码字符集 A-Z/0-9） |
| 1882 | `THAT IS THE WRONG` | `密码错误,` |
| 1883 | `CODE` | `请重新输入.` |
| 1887 | `MY MEMORY HAS BEEN` | `我的记忆已经` |
| 1888 | `BROUGHT BACK!` | `恢复了!` |
| 1889 | `DEFEAT GALIOUS AND` | `快去打败加利奥斯,` |
| 1890 | `SAVE PAMPERSE AS` | `救出潘珀丝,` |
| 1891 | `SOON AS POSSIBLE! GO!` | `刻不容缓!出发!` |

## 八、开发者选关画面（gamecycle.cpp 1926-1967）

| 行 | 英文 | 中文 |
|---|---|---|
| 1926 | `START ROOM:` | `起始房间:` |
| 1929 | `ROOM X: %.2i` | `房间 X: %.2i` |
| 1931 | `ROOM Y: %.2i` | `房间 Y: %.2i` |
| 1933 | `MAP: %.2i` | `地图: %.2i` |
| 1959 | `PRESS SPACE TO START` | `按空格键开始` |
| 1967 | `NOT VALID ROOM` | `无效的房间` |

## 九、STORY 剧情（gamecycle.cpp 1986-1998，12 行）

```
           STORY                     →        故事
POPOLON WENT INTO MT.ATOS TO        →  波波龙进入阿托斯山,
RESCUE APHRODITE KIDNAPPED          →  去营救被哈德诺斯
BY HUDNOS. BUT IT WAS A TRAP        →  掳走的阿佛洛狄忒.
MADE BY GALIOUS. HE ATTACKED        →  然而这是加利奥斯
THE CASTLE DURING POPOLON'S         →  设下的圈套.他趁
ABSENCE AND ALSO KIDNAPPED          →  波波龙不在时袭击了
AND IMPRISONED A BABY FROM          →  城堡,还掳走并囚禁了
THE HEAVEN WHO WAS SUPPOSED         →  一个天界的婴儿——
TO BE BORN TO POPOLON AND           →  那是若干年后本应
APHRODITE SEVERAL YEARS             →  降临在波波龙与
LATER...                            →  阿佛洛狄忒之间的孩子...
```

## 十、EPILOGUE 尾声与制作名单（gamecycle.cpp 2165-2232，68 行）

前 12 行剧情：

```
          EPILOGUE                  →        尾声
THANKS TO YOU,THE BABY WAS          →  多亏了你,宝宝
RESCUED SAFELY.THE KINGDOM          →  平安获救.王国
TOOK BACK PACE AND VIGOR.           →  恢复了安宁与活力.
POPOLON WAS AWARDED THE             →  波波龙因功绩
CROWN FOR HIS ACHIEVEMENT.IT        →  被授予王冠,并
WAS DECIDED THAT HE PROTECT         →  决定与阿佛洛狄忒
THE KINGDOM WITH APHRODITE          →  结为夫妻,终生
AS HIS WIFE FOR THE REST OF         →  共同守护这个王国.
THEIR LIVES.THIS LEGEND WILL        →  当人们快要失去
BE TOLD AGAIN WHEN THEY ARE         →  对爱的信念时,
APT TO LOSE BELIEF IN LOVE.         →  这段传说将被再次传颂.
```

其余 56 行：8 行空行保持；制作人员姓名（Y.HARUKI、I.AKADA、M.OZAWA、T.OKA、Y.HIRONAKA、K.OZAWA、S.YOSHINAWA、R.SHOGAKI、C.TANIGAKI、T.MIYOSHI、K.SHIRAKAGI、K.UEHARA）保持拉丁原文；标题行翻译：

| 英文 | 中文 |
|---|---|
| `       ORIGINAL  STAFF` | `      原版制作人员` |
| `       MAIN PROGRAMMER` | `       主程序` |
| `       SUB  PROGRAMMER` | `       程序` |
| `      GRAPHIC DESIGNER` | `      美术设计` |
| `       SOUND  CREATOR` | `      音乐制作` |
| `    PLANNER AND DIRECTOR` | `     策划与导演` |
| `   WE PROMISE TO CONTINUE` | `  我们承诺会继续` |
| `   SENDING ROMANTIC GAME` | `  传递浪漫的游戏` |
| `   MESSAGES.` | `  讯息.` |
| `   THANK YOU VERY MUCH` | `  衷心感谢你` |
| `   FOR YOUR JOINING IN` | `  参与这段` |
| `   THIS STORY.` | `  故事.` |
| `    PRESENTED BY KONAMI` | `   KONAMI 出品` |
| `    ORIGINALLY AT  1987` | `   原版发行于 1987 年` |
| `    REMAKE PRESENTED BY ` | `   重制版由` |
| `   SANTI ONTA�ON AT 2002` | `  SANTI ONTANON 于 2002 年献上`（Ñ 无字形，按原逻辑跳过） |

## 十一、选项菜单（gamecycle.cpp STATE 19，2268-2277）

| 行 | 英文 | 中文 |
|---|---|---|
| 2268 (x14,y2) | `OPTIONS MENU` | `选项菜单` |
| 2269 (x15,y5) | `QUIT GAME` | `退出游戏` |
| 2270 (x11,y7) | `MUSIC VOLUME: %.3i` | `音乐音量: %.3i` |
| 2272 (x12,y9) | `SFX VOLUME: %.3i` | `音效音量: %.3i` |
| 2275 (x13,y12) | `CASTLE    %s%i` | `城堡    %s%i` |
| 2276 (x13,y12) | `WORLD %.2i  %s%i` | `世界 %.2i  %s%i` |

## 十二、神殿/商店（sources/shrines.cpp）

神名（y5）：`DEMETER`→`得墨忒耳`、`ARES`→`阿瑞斯`、`HEPHAESTUS`→`赫菲斯托斯`、`DEATH`→`死神`、`ASCLEPIUS`→`阿斯克勒庇俄斯`、`ATHENA`→`雅典娜`

| 行 | 英文 | 中文 |
|---|---|---|
| 244 | `h F5 TO F9` | `h F5 至 F9`（h 图标保持） |
| 280-283 | `YOU WANT THE SECRET` / `CODE TO WAKEN` / `MY MEMORY KEEP THE` / `RECORDS ABOUT YOU?` | `你想要唤醒` / `我记忆的密码,` / `为你保存记录` / `吗?` |
| 284 | `   YES         NO` | `   是          否`（保持原偏移对齐选择光标） |
| 314-315 | `RESCUE THE BABY AS ` / `SOON AS POSSIBLE` | `请尽快救出` / `宝宝.` |
| 345 | `DID YOU GET THEM?` | `记下来了吗?` |
| 346 | `   YES` | `   是` |
| 355 | `SEE YOU AGAIN` | `后会有期` |
| 370-371 等 ×9 处 | `YOU CAN BUY SOME OF` / `MY TREASURE` | `你可以购买` / `我的宝物.` |
| 373-374 等 ×9 处 | `COINS ARE NOT` / `ENOUGH.` | `金币` / `不足.` |
| 391/482/643/733/823/913/1003/1096/1238/1311 | `   20    30    20` 等价格行 | 保持原文（纯数字，对齐商品图标） |
| 548-551 | `IF YOUR LOVER IS` / `KILLED,COME BACK` / `HERE WITH abc100,` / `dec100, AND fgc20.` | `如果你的恋人` / `被杀,就带着` / `abc100、dec100` / `和 fgc20 回来.`（abc/def/fgc 为图标字，保持） |
| 554-557 | `GIVE ME abc100,` / `dec100 AND fgc20 IN` / `RETURN FOR REVIVING` / `YOUR LOVER.` | `给我 abc100、` / `dec100 和 fgc20,` / `我就复活` / `你的恋人.` |
| 558 | `   YES       NO` | `   是        否`（保持偏移） |
| 597-599 | `THEN,YOU MUST FIGHT` / `ALL BY YOURSELF` / `GO,RIGHT NOW.` | `那么,你只能` / `独自战斗了.` / `现在就出发.` |
| 603-606 | `YOUR LOVER HAS` / `REVIVED, GO AND GET` / `BACK THE LITTLE BABY` / `TOGETHER. GO AHEAD!` | `你的恋人已经` / `复活了.快去` / `把宝宝一起` / `救回来吧!` |
| 1165-1167 | `SEE A FAIRY TO` / `RESTORE YOUR` / `VITALITY.` | `去找仙女` / `恢复你的` / `体力吧.` |
| 1177-1179 | `TAKE A MINE WITH YOU` / `WHEN YOU GO TO` / `WORLD 4` | `前往世界 4 时,` / `记得随身` / `带上地雷.` |
| 1189-1192 | `HIT THE WALL WITH` / `YOUR SWORD IF YOU` / `WANT TO GO TO THE` / `OPPOSITE SHORE.` | `如果你想去` / `对岸,就用剑` / `劈开面前的` / `墙壁.` |
| 1202-1203 | `APHRODITE.DO NOT BE` / `AFRAID OF WATER.` | `阿佛洛狄忒,` / `不要害怕水.` |
| 1213-1214 | `THE PURE WATER IS` / `INSIDE THE WALL.` | `纯净水就在` / `墙壁里面.` |
| 1272-1274 | `HIT THE WALL WHEN` / `YOU ARE HALFWAY OF` / `THE STAIRS.` | `当你走到楼梯` / `一半时,劈开` / `墙壁.` |
| 1284-1287 | `FIND THE SPELL` / `WRITTEN ON A STONE` / `MONUMENT UNDER THE` / `WATER.` | `找到那句刻在` / `水下石碑上的` / `咒语吧.` |
| 1346-1349 | `A GATE WHICH LEADS` / `TO GALIOUS WILL` / `APPEAR SOMEWHERE IN` / `THE CASTLE.` | `通往加利奥斯的` / `大门,将会出现` / `在城堡里的` / `某个地方.` |

## 十三、保持原文清单（机制绑定）

- 恶魔咒语 10 词（typed_word_p 匹配）：YOMAR、ELOHIM、HAHAKLA、BARECHET、HEOTYMEO、LEPHA、NAWABRA、ASCHER、XYWOLEH、HAMALECH
- 作弊词：zeus、umbrella（typed_word_p 匹配）
- 图标字母 a-h（神殿字符串内嵌物品图标）：abc100、dec100、fgc20、h
- 图形集/音效集目录名（g_path/s_path 派生，如 ORIGINAL、ALTERNATE、NARAMURA、BART、JORITO）
- SDL 键名（strupr(tmp)）
- 密码字符（generatepassword 输出，A-Z/0-9）
- 房间文件关键词（LADDER/STONE 等，数据非显示文本）
