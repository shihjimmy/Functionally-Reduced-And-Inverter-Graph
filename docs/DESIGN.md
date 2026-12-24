# fraig 設計說明

給要改這份程式的人看：每個類別負責什麼、每個指令怎麼做、為什麼這樣設計。
圖文版在 [`report.pdf`](report.pdf)，效能紀錄在 [`benchmarks.md`](benchmarks.md)。

## 1. 分層

```
main     main()、GuiServer          建立物件；命令列迴圈與本機 HTTP
  │
cmd      CmdParser、CmdExec         讀一行、找指令、執行；不知道電路的存在
  │
cir      指令 → CirMgr → Netlist    電路的物件模型、讀寫檔、報表、流程規則
  │                 SimState
  │                 cirVerify       獨立的等價檢查（用 MiniSat）
  │
core     FlatAig、PatternSim、       純演算法：只看陣列，不知道閘物件和指令
         CandidateClasses、
         ConeSolver、SatSweeper
sat      MiniSat                    第三方程式碼，不修改；只有 cirVerify 使用
util     字串、計時
```

上圖的線是**執行時的呼叫方向**。原始碼的依賴（誰 `#include` 誰）是：`main` → `cir` → `cmd`、`core`、`sat`；`cmd` → `util`。
`cmd` 呼叫的是抽象類別 `CmdExec`，`cir` 的指令實作它，所以 `cmd` 不認識 `cir`；`core` 不認識閘也不認識指令。
GUI 送的是指令字串，走和鍵盤相同的 `CmdParser`，所以兩者行為不可能不同。

**為什麼分成 `cir` 和 `core`？** 兩者的需求相反。編輯與報表需要「閘是物件、可以改接、可以問名字」；
模擬與證明只需要把同一個結構讀上百萬次，物件的指標會讓 CPU 一直等記憶體。
所以網表是物件，重的演算法先用 `FlatView` 抄成兩個連續的整數陣列（`FlatAig`），算完再把結果套回網表。

## 2. 類別

| 類別 | 責任 | 擁有 |
|---|---|---|
| `CirSession` | 目前的電路（可能沒有） | `unique_ptr<CirMgr>` |
| `CirMgr` | 把下面幾個組起來；流程規則。自己沒有演算法 | `Netlist`、`SimState` |
| `Netlist` | 閘的圖；編輯時維持 fanin、fanout、清單一致 | 所有閘 |
| `CirGate` 與五個子類別 | 一個閘的結構：ID、型別、fanin、名字 | — |
| `CirGateV` | 一條邊：閘指標 + 反相 | —（借用） |
| `SimState` | 模擬得到的值與 FEC 群組 | 自己的表格 |
| `FlatView` | 網表 → `FlatAig` 的快照，以及編號對照 | `FlatAig` |
| `core::FlatAig` | 以陣列表示的 AIG，節點依拓撲順序編號 | |
| `core::PatternSim` | 位元平行模擬 | 每個節點的值 |
| `core::CandidateClasses` | 「到目前為止分不開」的節點分組 | |
| `core::ConeSolver` | 專門回答小問題的 SAT 求解器 | 子句 |
| `core::SatSweeper` | 找出並證明所有相等的節點 | 以上三者 |
| `CmdParser` | 指令表、讀一行、dofile、歷史 | 所有指令物件 |
| `CirCommand` / `ParserCommand` | 指令的基底，分別借用 `CirSession&`、`CmdParser&` | |

sweep、optimize、strash、fraig、讀檔、寫檔、報表是**函式**，不是類別：它們沒有需要留到下一次的狀態。

## 3. 設計決定

**所有權。** `unique_ptr` 代表擁有，裸指標和參考代表借用。閘只由 `Netlist` 擁有；指令只由 `CmdParser` 擁有。
除 MiniSat 外沒有手寫的 `delete`。`main()` 先宣告 session、再宣告 parser，解構順序相反，所以指令一定比它借用的 session 早消失。

**編輯分兩段：`merge()` / `remove()`，最後 `commit()`。** 演算法一邊走 DFS 清單的副本一邊刪閘；
被刪的閘移到 `_removed`，記憶體到 `commit()` 才釋放，所以走訪中的指標一定有效。
fanout 清單也到 `commit()` 才一次清理：如果每刪一個閘就去清單裡找它，扇出很大的閘會讓總時間變成平方。

**閘只存結構。** 模擬值、FEC 編號、走訪標記屬於各自的演算法，放在它們自己的表格（以 ID 或節點編號為索引）。
閘因此不必認識任何演算法，也沒有共用的走訪計數器；一個 AIG 閘是 40 bytes。

**邊是值。** `CirGateV` 只能明確地從閘指標建立；`~e`、`e ^ inv` 產生新的邊。反相位元藏在指標最低位，只有這個類別知道。

**流程規則只在一處。** `CirMgr::whyNot(step)` 回傳 `optional<string_view>`：沒有值代表可以做，有值就是要印的訊息。

**驗證器刻意獨立。** `cirVerify` 自己解析檔案、建圖，用 MiniSat 下結論；`SatSweeper` 用的是 `ConeSolver`。
兩邊的求解器不同，所以其中一個有錯時，另一個會發現。驗證器只向 `core` 借用「猜哪兩個節點可能相等」的部分：
猜錯只會多問一次 SAT，不可能把不同的節點說成相等。

## 4. 演算法

n 是閘數。

| 指令 | 做法 | 時間 |
|---|---|---|
| 讀檔 | 先建所有閘並記下 fanin 的 literal，再依 ID 連接（fanin 可能定義在後面） | O(檔案) |
| sweep | 標記 DFS 清單與其 fanin，刪掉沒標記的 AIG 與 UNDEF | O(n) |
| optimize | 依 DFS 順序套用 `a&0`、`a&1`、`a&a`、`a&!a` | O(n) |
| strash | 依 DFS 順序，以兩條 fanin 為鍵查雜湊表 | 平均 O(n) |
| 模擬 | 一次 512 個樣本；群組依「固定相位修正後的值」切分 | 每批 O(n) |
| fraig | 見下 | O(n) + 證明 |

依 DFS 順序走一遍就夠，因為走到某個閘時，它的 fanin 已經是最終的樣子。

### 4.1 SatSweeper

依拓撲順序處理每個節點 n：

1. 把 n 的 fanin 換成**已證明的代表**。如果因此變成常數、變成其中一個 fanin，或和既有的 AND 相同，直接合併。
2. 否則看模擬分組：n 之前、同一組、代表自己的節點最多一個，記為 r。沒有就讓 n 代表自己。
3. 證明 n ≡ r（可差一個反相）：
   - 整個電路的輸入 ≤ 12 個：一開始就模擬過所有輸入組合，同組就是相等，不必再證明。
   - 兩者的錐合起來輸入 ≤ 12 個：把 2^k 種組合全部算一遍。
   - 其他：用 `ConeSolver` 問兩個問題，「n=1 且 r=0 可能嗎」「n=0 且 r=1 可能嗎」。
4. 不相等就得到反例。把它和 63 個「只差一個輸入」的變化一起模擬，切開所有被它分開的群組，再回到 2。

**為什麼快**：第 1 步讓後面的錐越來越小，多數節點根本不用證明；`ConeSolver` 只決定錐內變數的值
（一般的求解器要替它認識的每個變數都找到值才會回答「可滿足」）。

**為什麼正確**：合併只來自結構相同、窮舉、或 SAT 的「不可能」。代表的編號一定比較小，所以不會產生迴圈。
UNDEF 可以是任何值，在證明中是自由輸入，但不拿來當代表。
一個問題超過 20 萬次衝突就放棄這一對：電路少合併一點，但仍然正確。

### 4.2 CIRVerify

兩個電路建進同一張結構雜湊圖，每對輸出依序用結構、隨機模擬、SAT 決定。SAT 之前先由輸入往輸出逐一證明內部節點相等，
做法和 4.1 的 1、2、4 相同，證明用 MiniSat。回報的反例都會重新計算一次，確認兩邊真的不同。

## 5. GUI

`GuiServer` 只聽 127.0.0.1。指令在工作執行緒執行，網頁輪詢進度；進度就是指令自己印的 `\r` 文字。
電路依邏輯深度分欄，欄內依 fanin 的平均位置排序。超過 3000 個閘改畫直線，超過 20000 個不做移動動畫。

## 6. 測試

見 [`tests/README.md`](../tests/README.md)。改 `core` 時看 `tests/unit/test_core.cpp`：
求解器和暴力法、MiniSat 比對；掃描器必須**恰好**找出所有相等的節點。
