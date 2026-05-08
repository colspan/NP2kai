# PC-98 Cバス拡張ボード制御デバイスドライバ解析

## 1. 構成概要

`SCAN.EXE`と`POPSCAN.EXE`は、PC-98の**Cバス拡張ボード**（スキャナ）を制御するためのドライバプログラム群。

- **SCAN.EXE** (43,780 bytes): スキャナ制御の核心ドライバ（MSC 2.x系ランタイム）
- **POPSCAN.EXE** (155,220 bytes): 高機能スキャナ制御アプリ（MSC 3.x/4.x系、BLT Version 4.5）

両ファイルともMS-DOS MZ形式の実行ファイル。16bitリアルモード/プロテクトモード混合コード。

---

## 2. Cバス制御の核心インタフェース

PC-98のCバスデバイス制御は**8つのBIOSインタラプト**に集約される。

| インタラプト | 機能 | 説明 |
|---|---|---|
| **INT 0x39** | CバスメインBIOS | デバイスデータ読み出し・コマンド送信 |
| **INT 0x38** | CバスIRQ管理 | 割り込みベクタの登録/解除（IRQ enable = `sti`相当） |
| **INT 0x3D** | CバスデバイスDR | ドライバ認識・初期化、far pointer (ES:BX) の返却 |
| **INT 0x3C** | CバスIRQ登録 | FPUデータポインタの取得 (ES:BX -> FPU shared area) |
| **INT 0x3A** | Cバスモード設定 | FPU演算結果のコミット・最終化 |
| **INT 0x35** | Cバスデバイス認識 | デバイスID取得（16bit word: `0x0199`） |
| **INT 0x37** | CバスIRQハンドラ | ハンドラチェーン管理 |
| **INT 0x34** | FPUデータ変換 | 浮動小数点スキャンデータ変換（黒箱、メモリ/FPUスタック経由パラメータ） |

---

## 3. SCAN.EXE の制御シーケンス

### 3.1 初期化（アドレス 0x222-0x313）

```
INT 0x4B (dos_set_handler)  → INT 19hネットワークブートハンドラ登録
INT 0x4B (dos_set_handler)  → ドライバのコードセグメント設定
INT 0x1A (dos_get_time)     + INT 0x65/0x67  → システムタイマー同期
INT 0x74 (dos_get_version)  → DOSバージョンチェック
INT 0x25/0x26 (dos_read/write_disk) → 物理ディスクI/O
```

### 3.2 スキャンデータ読み出し（アドレス 0xA80-0xAFE）

```asm
; データ取得ループ（SCAN.EXE.asm ~line 1042）
INT 0x39          ; Cバスからスキャンデータを読み出し
INT 0x3D          ; ドライバ状態フラグを読み出し
INT 0x3C          ; IRQベクタ取得
INT 0x34          ; FPUデータ変換
; AX,BX → スキャンデータword
; [es:bx+si] に2バイトデータを書き込み
```

### 3.3 ポートI/O（アドレス 0x546E/0x54C0）

```asm
in al, dx         ; DXレジスタ経由でスキャナステータス読み出し
int 0x21          ; DOSサービスでエラーハンドリング
```

### 3.4 メモリ管理（アドレス 0x200/0x238）

```
INT 0x25 (ax=0x56) / INT 0x26 (ax=0x5f) → メモリブロック確保
INT 0x4D (ax=0x4d)  → メモリブロック変更有効化
INT 0x7C (ax=0x7c)  → メモリ解放
```

---

## 4. POPSCAN.EXE の制御シーケンス

### 4.1 初期化（アドレス 0x200-0x286）

```
INT 0x42 (dos_get_version)  → DOSバージョンチェック
call 0x1a3a:0x4            → INT 2Fhマルチキャスト（DR-DOS/EMS）
INT 0x4B                    → ハンドラ登録
INT 0x4D                    → メモリ管理
```

### 4.2 デバイス管理構造体

| アドレス | 内容 |
|---|---|
| `es:[0x256c]` | バッファセグメント記述子（0xb7a-0xb88, 5ペア=10word） |
| `es:[0x256e]` | スキャンデータ構造体（0xbd2-0xbe0, 5ペア=10word） |
| `es:[0x2570]` | 転送済み位置（0xac0-0xac2） |
| `es:[0x2576]` | 転送サイズ情報 |
| `es:[0x2594]` | カラー/グレースケール設定 |
| `es:[0x259e]` | スキャン解像度 |
| `es:[0x25a0]` | ロック済みスキャン状態（lock prefix使用） |
| `es:[0x25a2]` | ドライバ識別子 |
| `es:[0x25a4]` | スキャン領域座標 |
| `es:[0x25d2]` | モードセレクタ（0x166: 0-4の5モード） |
| `es:[0x25d4]` | バッファ領域（0xb7a-0xb88） |
| `es:[0x2b30]` | コマンドデータ長 |
| `es:[0x2b32]` | デバイス状態（0なら待機） |
| `es:[0x2b34]` | パラメータブロック |
| `es:[0x2b36]` | データ構造体 |
| `es:[0x2b38]` | モードフラグ（0x1で有効） |
| `es:[0x2b3a]-[0x2b40]` | パラメータ格納 |
| `es:[0x11e]` | スキャンモード（0x3/0x4判定） |

### 4.3 スキャンモード切替（アドレス 0x2164）

```
es:[0x25d2]:[0x166]  モード選択:
  0 → call 0x9ef4  （白黒/モノクロ）
  1 → call 0x882e  （256階調グレースケール）
  2 → call 0xb95c  （Hi-Colors 15/16bit）
  3 → call 0x9fb0  （Colors 24bit）
  4 → call 0xb268  （高解像度モード）
```

### 4.4 ハードウェア制御命令

```asm
out 0x25, al        ; Cバス拡張ボード制御ポート
out dx, al          ; DX指定ポート経由データ出力
in al, dx           ; スキャナステータス読み出し
lock mov es,[0x25a0] ; 排他制御（スキャン中ロック）
```

---

## 5. デバイスドライバが満たすべき要件

### A. 初期化要件

1. INT 0x39（CバスBIOS）経由でデバイス認識
2. INT 0x3Dでドライバをデバイスに認識させる
3. INT 0x3CでIRQベクタを登録
4. INT 0x35でデバイスID/仕様を取得
5. INT 0x4BでINT 19hハンドラチェーンに登録（ネットブート回避）

### B. 制御要件

1. `out 0x25,al`でCバスボードのコントロールレジスタにアクセス
2. `out dx,al`/`in al,dx`でDXレジスタ経由のダイナミックポートI/O
3. `lock mov es,[0x25a0]`によるスキャン中排他制御（F0プレフィックス使用）
4. INT 0x38でIRQ管理（登録/解除/状態監視）
5. INT 0x3Aでスキャンモード（解像度/色深度）を切り替え

### C. データ転送要件

1. INT 0x39でスキャンデータをポーリングまたはIRQベースで取得
2. INT 0x34でFPUによる浮動小数点変換
3. INT 0x37でIRQハンドラチェーン管理
4. バッファリング構造体（0xb7a-0xb88, 0xbd2-0xbe0）によるDMA風転送
5. データwordを[es:bx+si]に2バイト単位で書き込み

### D. エラー/状態管理要件

1. INT 0x3D呼び出し後の`[bp-0x9d]`フラグでエラー/完了判定
2. `repne scasb` + `xor ax,ax`でデータ終端（NULL: `0x00`）を検出
   - **修正**: 当初は `0xFF62/0xFF63` と誤認していたが、アセンブリの `mov si, 0xff62` は16bit即値ロードであり、`scasb` 検索対象ではない。実際の終端は `repne scasb` で検索される **NULLバイト (0x00)**。
3. XORチェック（0x6696/0x729E/0x6686）でデータ整合性検証
4. INT 0x11（システム情報）/ INT 0x12（メモリサイズ）でハードウェア確認
5. スキャン領域座標（0x490-0x496）の範囲チェック

### E. メモリ要件

1. INT 0x25/0x26（物理ディスクI/O）と組み合わせたメモリ確保
2. `neg ax; shl ax,3`によるスキャンサイズ計算（横幅*8バイト単位）
3. `int 0x34` + FPU命令（`fmul`/`fisub`/`fild`/`fld`/`fstp`）によるデータ変換
4. ES:DI→DS:SI間の`movsw`（16バイト単位）転送

---

## 6. 解析対象ファイル

| ファイル | サイズ | 役割 |
|---|---|---|
| `tmp/asm/SCAN.EXE.asm` | 43,780 bytes | スキャナ制御中核ドライバ |
| `tmp/asm/POPSCAN.EXE.asm` | 155,220 bytes | 高機能スキャナ制御アプリ |
| `tmp/asm/POPMAIN.EXE.asm` | 132,121 bytes | メインPOPドライバ（INT 0x39/0x35/0x3Dハンドラ） |
| `tmp/asm/POPTITL.EXE.asm` | 39,425 bytes | POP-199タイトル/初期化コード |
| `tmp/asm/EC.EXE.asm` | 45,841 bytes | 拡張カードドライバ |
| `tmp/asm/MV100.EXE.asm` | 16,589 bytes | MV100ドライバ |
| `tmp/asm/MV100F.EXE.asm` | 15,416 bytes | MV100Fドライバ（スキャナハンドラ含む） |
| `SCAN.EXE` | 43,780 bytes | バイナリ（MZ形式） |
| `POPSCAN.EXE` | 155,220 bytes | バイナリ（MZ形式） |

---

## 7. 参照データ

- SCAN.EXE Entry Point: 0x200
- POPSCAN.EXE Entry Point: 0x200
- SCAN_DRV string: POPSCAN.EXE offset 0x2407C (147580)
- SCAN_DIR string: POPSCAN.EXE offset 0x2408C (147596)
- SCANSIZE table: POPSCAN.EXE offset 0x23172 (143730)
- Copyright: "Copyright (C) 1990-1993. BLT Version 4.5-POP299"

---

## 8. NP2kai Cバス実装（scsncb）

### 8.1 ファイル構成

| ファイル | 役割 |
|---|---|
| `cbus/scsncb.h` | ヘッダ - `_SCSNCB` 構造体、列挙体、関数宣言 |
| `cbus/scsncb.c` | 本体 - I/Oコールバック、FPU変換、イベント駆動転送 |
| `cbus/cbuscore.c` | `scsncb_reset`/`scsncb_bind` を `resetfn[]`/`bindfn[]` へ登録 |
| `pccore.h` | `NP2CFG` に `usescnn`/`scnirq` 設定フィールド追加 |
| `nevent.h` | `NEVENT_SCSNCB` 列挙値・`NEVENT_MAXEVENTS` 更新 |
| `CMakeLists.txt` | `SUPPORT_SCSNCB` を `NP2kai_common_definitions` に追加 |

### 8.2 I/Oポートマッピング

| I/Oポート | 関数 | 機能 |
|---|---|---|
| `0xC8000` (`port+0`) | `scsncb_o0` / `scsncb_i0` | データ読出（INT 0x39）、制御ポート（out 0x25, al） |
| `0xC8002` (`port+2`) | `scsncb_o2` / `scsncb_i2` | コマンド/デバイスID（INT 0x35/0x3D） |

### 8.3 INT 0x39 / INT 0x3D 連携

アセンブリの典型的なデータ取得パターン：
```asm
int 0x39          ; データread → scsncb_i0()がlow byteを返す
int 0x3D          ; ステータスread → scsncb_i2()がword値(デバイスID/終端パターン)を返す
cmp [bp-0x9e], di ; 期待値との比較（終端検出）
```

DONE状態では `int 0x3D` は `0x6362` を返し、SCAN.EXEの `cmp [bp-0x9e], di` で終端検出される。

### 8.4 データフォーマット

- モード別bpp: `SCNM_MONO/GRAY/HIGHRES` = 2byte, `SCNM_HICOLOR/COLOR` = 4byte
- 終端マーカー: **NULL (0x00)** - `repne scasb` + `xor ax,ax` で検索
- リトルエンディアン

### 8.5 スキャン状態機械

```
IDLE -> SCAN -> DONE
                \-> ERROR
```

### 8.6 FPU変換（INT 0x34）

INT 0x34は**黒箱FPU変換**として動作。パラメータはFPUスタックと固定メモリ（`[0x20d2]`, `[0x20fa]`, `[0x20e6]`）経由で渡される。
 emulator側でgain/offsetをセットする経路がないため、現在はraw透過（pass-through）としている。

### 8.7 INT 0x38 / INT 0x3C / INT 0x3A / INT 0x3B

| INT | 役割 |
|---|---|
| 0x38 | IRQ enable（`sti`相当、`out 0x25, al` 後のスキャン応答許可） |
| 0x3C | FPUデータポインタ取得（ES:BX -> FPU shared area） |
| 0x3A | FPU演算結果のコミット/最終化 |
| 0x3B | ハードウェアモード/パラメータ書き込み |
| 0x39 | IRQ disable（クリティカルセクションエントリー） |

### 8.8 設定項目（NP2CFG）

| フィールド | 型 | 意味 |
|---|---|---|
| `usescnn` | UINT8 | スキャナデバイス有効（0/1） |
| `scnirq` | UINT8 | IRQ番号選択（0=IRQ3, 1=IRQ5, 2=IRQ6, 3=IRQ12） |

### 8.9 既知の制限

- スキャンデータ生成はテスト用勾配パターン。実際のスキャン画像データは未対応
- INT 0x34（FPUコンバートパラメータ）はraw透過（ gain/offset パラメータの渡経路未実装）
- INT 0x3B（モード/パラメータ書き込み）は未実装
- INT 0x3C/0x3A/0x3DのFPU関連機能は簡易実装
- XORチェック、MVPARA設定解析などは未実装
