# BigTime Rain

Pebble Time 2 (emery) 用の大きな文字の watch face。

- 上段左: 曜日と月/日（Bebas Neue）
- 上段右: 現在地の向こう 12 時間の 1 時間ごとの降水量（棒グラフ）、当日の予報最低/最高気温（°C）、地名（ローマ字）
- 下段: `hh mm ss` を大きな 7 セグメント数字で表示。24 時間制固定、秒は強調色

棒グラフの縦軸は雨量（上端が 5 mm/h）、横軸は時刻（始点・6 時間後・12 時間後）。
色は 1 mm/h 未満が水色、1–5 mm/h が青、5 mm/h 以上が橙。

## データの取得元

- 予報: [Open-Meteo](https://open-meteo.com/)（API キー不要）。起動時と 30 分ごとに更新する。
- 地名: [BigDataCloud](https://www.bigdatacloud.com/) の逆ジオコーディング（API キー不要）。
  小数 2 桁に丸めた座標を送り、結果はスマホに保存して約 2 km 動くまで再問い合わせしない。

位置情報はスマホ側で取得し、上の 2 つへの問い合わせにだけ使う。

## ビルド

```bash
pebble build                      # build/bigtime-weather.pbw
pebble install --phone <IP>       # 実機へ転送
```

## 公開

プロジェクトフォルダの中で実行する（`--pbw` を付けても `package.json` を読む）。

```bash
pebble login
pebble publish --pbw build/bigtime-weather.pbw --non-interactive \
  --name "BigTime Rain" --description "<説明文>" \
  --screenshots docs/emery_screenshot.png
```

## フォント

Bebas Neue（SIL Open Font License 1.1、`resources/fonts/OFL-BebasNeue.txt`）。
