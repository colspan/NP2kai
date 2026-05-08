# Cバススキャナ仮想デバイス 実装レポート

## 概要

PC-98 CTI POP-199/299 スキャナ（Cバス拡張ボード）を NP2kai エミュレータの仮想デバイスとして実装した。

既存の `scanner_driver.py`（Python リインプリメンテーション）で解析済みの HW セマンティクス・INT 0x34-0x3D・FPU 変換・XOR チェック・MVPARA 設定解析の知見を C 実装に転用する。

## ファイル構成

| ファイル | 役割 |
|----------|------|
| `cbus/scsncb.h` | ヘッダ - `_SCSNCB` 構造体、列挙体、関数宣言 |
| `cbus/scsncb.c` | 本体 - I/O コールバック、FPU 変換、イベント駆動転送 |
| `cbus/cbuscore.c` | 修正 - `scsncb_reset`/`scsncb_bind` を `resetfn[]`/`bindfn[]` へ登録 |
| `pccore.h` | 修正 - `NP2CFG` に `usescnn`/`scnirq` 設定フィールド追加 |
| `nevent.h` | 修正 - `NEVENT_SCSNCB` 列挙値・`NEVENT_MAXEVENTS` 更新 |
| `sdl/Makefile.common` | 修正 - `NP2DEFINE` に `-DSUPPORT_SCSNCB` 追加 |

## C バスアーキテクチャ

NP2kai の C バスデバイスは、`cbuscore.c` の `resetfn[]`/`bindfn[]` 配列に各デバイスの初期化・バインド関数を登録し、デバイス側が `iocore_attachout`/`iocore_attachinp` で I/O ポートコールバックを紐付けるパターン。

`mpu98ii.c` が最も近い参考実装。本実装も同パターンに従う。

## ポート構成

| I/O ポート | 関数 | 機能 |
|------------|------|------|
| `port+0` (0xC8000) | `scsncb_o0` / `scsncb_i0` | データ読出（INT 0x39） |
| `port+2` (0xC8002) | `scsncb_o2` / `scsncb_i2` | コマンド / デバイスID（INT 0x35/0x3D） |

## 制御ポート（0x25）セマンティクス

```
out 0x25, al  // bit0=スキャン開始, bit1=待機/リセット, bit7=エラー
in  al, 0x25  // status byte 返す

bit 0 (BUSY):     スキャン中=1
bit 1 (DR):       データ準備=1
bit 2 (FAULT):    エラー=1
bit 7 (READY):    INT 0x39 読める=1
```

| bit | 書き込み（out 0x25, al） | 意味 |
|-----|------------------------|------|
| 0 | `out 0x25, al & 0x01` | スキャン開始 |
| 1 | `out 0x25, al & 0x02` | リセット / IDLE 復帰 |
| 2 | `out 0x25, al & 0x04` | モード切替（mode_sel を更新） |
| 3 | `out 0x25, al & 0x08` | IRQ デアサート |
| 4 | `out 0x25, al & 0x10` | ラッチ |

## イベント駆動データ転送

NP2kai の `nevent` システムでスキャンデータを逐次転送する。DPI に応じて転送間隔（クロック数）を変える。

```
DPI <= 75   -> divisor 1000
DPI <= 100  -> divisor 2000
DPI <= 150  -> divisor 3000
DPI <= 200  -> divisor 4000
DPI <= 300  -> divisor 6000
DPI <= 400  -> divisor 8000
DPI >  400  -> divisor 12000

clock = pccore.realclock / divisor
```

各 tick で：
1. バッファから次の 2byte word を読む
2. FPU 変換（`gain * raw - offset` +ガンマ）を適用
3. `INT 0x39` 読める状態にして IRQ 発行
4. 次の転送を `nevent_set` でスケジュール

完了時：
- `lock_flag` クリア（`mov es:[0x25a0]` ロック解除）
- `control` bit0 クリア
- IRQ デアサート

## FPU 変換

x87 FPU シークエンス `fld -> fmul -> fisub -> fistp` をシミュレート：

```c
double result = (double)raw * scsn.gain - scsn.offset;
if (scsn.crvflg) {
    // ガンマ補正: 255 * (v/255)^(100/tht)
    double gamma = (scsn.tht > 0) ? (scsn.tht / 100.0) : 1.0;
    if (gamma < 0.1) gamma = 0.1;
    result = 255.0 * pow(v / 255.0, 1.0 / gamma);
}
```

## データフォーマット

- モード別 bpp: `SCNM_MONO/GRAY/HIGHRES` = 2byte, `SCNM_HICOLOR/COLOR` = 4byte
- 終端マーカー: `0x62` (LO), `0x63` (HI) - `scasb` 検索ターゲット
- リトルエンディアン

## スキャン状態機械

```
IDLE -> SCAN -> DONE
                \-> ERROR
```

## 設定項目（NP2CFG）

| フィールド | 型 | 意味 |
|------------|-----|------|
| `usescnn` | UINT8 | スキャナデバイス有効（0/1） |
| `scnirq` | UINT8 | IRQ番号選択（0=IRQ3, 1=IRQ5, 2=IRQ6, 3=IRQ12） |

## コンパイル検証

- CMake (`USE_SDL=2`, `BUILD_WX=OFF`, `BUILD_X=ON`)
- `gcc -pedantic -Wall -Wextra` モード
- スキャナ由来のエラー・警告はゼロ
- 最終バイナリ: `xnp21kai_sdl2` (13MB)

## 既知の制限

- スキャンデータ生成はテスト用勾配パターン。実際のスキャン画像データは未対応
- INT 0x34（FPUコンバートパラメータ）, 0x38（IRQ管理）, 0x3A（モード設定）, 0x3C（IRQ管理）, 0x3D（ドライバ状態）などの一部INT機能は簡易実装
- `scanner_driver.py` で解析済みの XOR チェック、MVPARA 設定解析などは未実装
