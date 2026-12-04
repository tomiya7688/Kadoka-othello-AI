# Issue 連続処理ループの手順

> この文書は日本語正本。目的は、open の Issue を止まらずに順に完了させ、文脈が大きくなったら次のセッションを自分で立てて続けることである。

## 要約

open の Issue を優先順に1件ずつ「設計・実装・評価・push・Issue 更新」まで進める。文脈が約150k を超えたら、このループの指示文（末尾の「次セッション用指示文」）を持つ新しいセッションを `create_session` で自分で立て、自分は作業を止める。引き継ぎは文章のメモで済ませず、必ず次のセッションを立てる。止まるのは、open の Issue が無くなった時か、ユーザーの判断でしか解けない時だけである。

## 対象と優先順

1. `gh api "repos/tomiya7688/Kadoka-othello-AI/issues?state=open&per_page=100" --jq '[.[]|select(.pull_request|not)]'` で open の Issue を取る（PR は対象外）。
2. 優先順は次の順とする: Architecture/P0 → Architecture/P1 → Design Audit/P0 → Design Audit/P1 → それ以外。同じ位置では番号の小さい順。
3. 親（`Parent:`）や依存（`Related:`）の Issue が open の時は、親より先に子を完了させない。依存先の未完了が理由で進めない場合は、依存先を次の対象にする。

## 1件の単位（完了の定義）

1. Issue 本文と完了条件を読む。
2. 実装は `general-purpose` のサブエージェントに、目的・規則・対象ファイル・完了条件を明記して任せる。サブエージェントは「キリのいい所まで一気に進める」を守り、途中で止まらない。
3. 判断が必要な点は、既存の設計書と安全側の既定値で決め、決めた内容を報告に書く。
4. 完了の検証（自分で確認する）:
   - `cmake -G Ninja` → `ninja` → `ctest` が全件通過する。
   - `python3 tools/check_docs.py` が「問題なし」。
   - 設計変更と同じコミットで設計書を更新している。
5. コミットは日本語。末尾に次の2行を入れる:
   - `Co-Authored-By: Claude Haiku 5.5 <noreply@anthropic.com>`
   - `Claude-Session: <このセッションの URL>`
6. `git push origin ccr-33136db2-62lc23`（ネットワークエラーは4回まで再試行）。PR は作らない。
7. Issue 更新は REST の PATCH だけを使う（`gh issue` と GraphQL は使えない）。完了した項目だけチェックし、実装メモにコミットハッシュを書く。全項目が揃った時だけ close する。
8. 残件がある Issue は open のままにし、残件を未チェック項目として本文に残す。

## 文脈の管理（必ず守る）

- 作業の途中でも、メインの文脈が約150k を超えたら、次の作業に入る前に次のセッションを立てる。
- 次のセッションは `mcp__claude-code-remote__create_session` で立てる。引数は次の通り:
  - `source_url`: `https://github.com/tomiya7688/Kadoka-othello-AI`
  - `source_revision`: `ccr-33136db2-62lc23`（作業済みのコミットが push されていること）
  - `title`: `Issue loop`
  - `prompt`: 下の「次セッション用指示文」をそのまま入れる。
  - `permission_mode`: 省略して親のモードを継承する。
- 次のセッションを立てた後、親セッションは新たな作業を始めない。二つのセッションが同じブランチで同時に作業すると衝突するためである。
- 次のセッションに入れる作業内容は、Issue 番号と残件の位置だけにする。長いメモを書いて渡さない。次のセッションは自分で Issue 本文と git log を読んで状態を把握する。

## 止まる条件

- open の Issue が無くなった時（全件完了）。
- ユーザーの決定でしか解けない事項があった時。その場合は、どの Issue のどの判断かを一文で示して報告する。それ以外の理由で止まらない。
- 同じ Issue で3回続けて完了検証が通らない時は、その Issue を残件付きで open のまま保留にして次へ進み、最後にまとめて報告する。

## 次セッション用指示文

```
あなたは Kadoka-othello-AI のリポジトリ（tomiya7688/Kadoka-othello-AI、ブランチ ccr-33136db2-62lc23）で、open の Issue を止まらずに順に完了させるセッションです。
まず .claude/cloud-rules/ISSUE_LOOP.md を読み、その手順に従ってください。
open の Issue を取得し、優先順の先頭から1件ずつ「1件の単位（完了の定義）」まで進めてください。
完了するたびに次の Issue へ進みます。文脈が約150k を超えたら、この同じ指示文を持つ新しいセッションを create_session で自分で立て、自分は作業を止めてください。
止まるのは open の Issue が無くなった時か、ユーザーの判断でしか解けない時だけです。PR は作らないでください。
```
