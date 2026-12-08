#include "kadoka_othello/opening_bundle.hpp"

#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::opening_bundle {

namespace fs = std::filesystem;

namespace {

// 履歴の書式の識別子（champion の過去の pointer を並べる）
constexpr const char* kBundleHistoryFormat = "kadoka.bundle_history.v1";

// 内容の sha256 を sha256:<hex> の形で返す
std::string sha256_of(const std::string& bytes) {
    Sha256Hasher hasher;
    hasher.update(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    return "sha256:" + hasher.finish_hex();
}

// ファイルを丸ごと読む。読めなければ例外にする
std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::invalid_argument("opening bundle: ファイルを読めません: " + path.string());
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// 一時ファイルに書いてから rename で差し替える（同じ名前への書き換えを途中で見せない）
void write_file_atomic(const fs::path& path, const std::string& content) {
    const fs::path tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::invalid_argument("opening bundle: 一時ファイルを作れません");
        out << content;
        out.flush();
        if (!out) throw std::invalid_argument("opening bundle: 書き込みに失敗しました");
    }
    fs::rename(tmp, path);
}

// ファイル名がディレクトリの外を指さないことを確かめる
void check_file_name(const std::string& name) {
    if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos ||
        name.find("..") != std::string::npos) {
        throw std::invalid_argument("opening bundle: ファイル名が不正です");
    }
}

// JSON の文字列を読む
std::string str_of(const JsonValue* v, const char* name) {
    if (v == nullptr || v->kind != JsonValue::Kind::String) {
        throw std::invalid_argument(std::string("opening bundle: 文字列の項目が不正です: ") + name);
    }
    return v->string;
}

// JSON の非負の整数を読む
std::uint64_t int_of(const JsonValue* v, const char* name) {
    if (v == nullptr || v->kind != JsonValue::Kind::Number || v->number < 0.0 ||
        v->number != static_cast<double>(static_cast<std::uint64_t>(v->number))) {
        throw std::invalid_argument(std::string("opening bundle: 整数の項目が不正です: ") + name);
    }
    return static_cast<std::uint64_t>(v->number);
}

// 名前の pointer（bundle_name と fingerprint）を JSON にする
std::string pointer_json(const std::string& bundle_name, const std::string& fingerprint) {
    return "{\"format\":" + json_quote(kBundlePointerFormat) + ",\"bundle_name\":" + json_quote(bundle_name) +
           ",\"manifest_fingerprint\":" + json_quote(fingerprint) + "}";
}

// 1 つの pointer の JSON を読む
std::pair<std::string, std::string> read_pointer(const JsonValue& root) {
    if (str_of(root.find("format"), "format") != kBundlePointerFormat) {
        throw std::invalid_argument("opening bundle: pointer の形式が不正です");
    }
    return {str_of(root.find("bundle_name"), "bundle_name"),
            str_of(root.find("manifest_fingerprint"), "manifest_fingerprint")};
}

// bundle 名（id@version）を作る
std::string bundle_name_of(const BundleManifest& m) {
    return m.bundle_id + "@" + std::to_string(m.version);
}

}  // namespace

/*
{
  "責務": { "manifest_to_json": "manifest を kadoka.specialized_opening_bundle.v1 の JSON 文字列にする（#289）" },
  "引数": { "manifest": "manifest" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
std::string manifest_to_json(const BundleManifest& m) {
    std::ostringstream out;
    out << "{\n  \"format\": " << json_quote(kOpeningBundleManifestFormat) << ",\n";
    out << "  \"bundle_id\": " << json_quote(m.bundle_id) << ",\n";
    out << "  \"version\": " << m.version << ",\n";
    out << "  \"code_version\": " << json_quote(m.code_version) << ",\n";
    out << "  \"seed_checksum\": " << json_quote(m.seed_checksum) << ",\n";
    out << "  \"compatibility_policy\": " << json_quote(m.compatibility_policy) << ",\n";
    out << "  \"book\": {\"file\": " << json_quote(m.book.file) << ", \"checksum\": " << json_quote(m.book.checksum) << "},\n";
    out << "  \"fallback_model\": {\"file\": " << json_quote(m.fallback_model.file)
        << ", \"checksum\": " << json_quote(m.fallback_model.checksum) << "},\n";
    out << "  \"fallback_book_checksum\": " << json_quote(m.fallback_book_checksum) << "\n}\n";
    return out.str();
}

/*
{
  "責務": { "manifest_fingerprint": "manifest の内容の sha256 を返す。版の文字列ではなく内容で同一性を決める（#289）" },
  "引数": { "manifest": "manifest" },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし"
}
*/
std::string manifest_fingerprint(const BundleManifest& manifest) {
    return sha256_of(manifest_to_json(manifest));
}

/*
{
  "責務": { "parse_manifest": "manifest の JSON を厳密に読み、形式と値を検査する（#289）" },
  "処理": [
    "format が kadoka.specialized_opening_bundle.v1 であることを確認する",
    "必須の項目と型を確認する。ファイル名にパス区切りや .. が無いことを確かめる",
    "compatibility_policy が exact_book_checksum であることを確認する"
  ],
  "引数": { "text": "JSON 文字列" },
  "戻り値": { "BundleManifest": "検査済みの manifest" },
  "エラー": { "std::invalid_argument": "形式・型・値の不正、未知の版、未知の互換性方針のいずれか" }
}
*/
BundleManifest parse_manifest(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object ||
        str_of(root.find("format"), "format") != kOpeningBundleManifestFormat) {
        throw std::invalid_argument("opening bundle: manifest の形式または版が不正です");
    }
    BundleManifest m;
    m.bundle_id = str_of(root.find("bundle_id"), "bundle_id");
    m.version = int_of(root.find("version"), "version");
    m.code_version = str_of(root.find("code_version"), "code_version");
    m.seed_checksum = str_of(root.find("seed_checksum"), "seed_checksum");
    m.compatibility_policy = str_of(root.find("compatibility_policy"), "compatibility_policy");
    if (m.compatibility_policy != "exact_book_checksum") {
        throw std::invalid_argument("opening bundle: 未知の互換性方針です");
    }
    const JsonValue* book = root.find("book");
    const JsonValue* model = root.find("fallback_model");
    if (book == nullptr || book->kind != JsonValue::Kind::Object || model == nullptr ||
        model->kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("opening bundle: book または fallback_model がありません");
    }
    m.book.file = str_of(book->find("file"), "book.file");
    m.book.checksum = str_of(book->find("checksum"), "book.checksum");
    m.fallback_model.file = str_of(model->find("file"), "fallback_model.file");
    m.fallback_model.checksum = str_of(model->find("checksum"), "fallback_model.checksum");
    m.fallback_book_checksum = str_of(root.find("fallback_book_checksum"), "fallback_book_checksum");
    check_file_name(m.book.file);
    check_file_name(m.fallback_model.file);
    if (m.bundle_id.empty() || m.bundle_id.find('@') != std::string::npos) {
        throw std::invalid_argument("opening bundle: bundle_id が不正です");
    }
    return m;
}

/*
{
  "責務": { "publish_bundle": "bundle を staging で完全に検査し、合格したものだけ不変の bundle ディレクトリにする（#289）" },
  "処理": [
    "book と model の内容の sha256 を作り、manifest の checksum と一致することを確認する",
    "fallback_book_checksum が book の checksum と一致することを確認する（互換性）",
    "staging ディレクトリに書き出し、load_bundle_dir で読み直して検査する",
    "検査に通ったら bundles/<id>@<version> へ rename する。同じ id@version が既にあれば拒否する（不変）"
  ],
  "引数": { "root": "保存先のルート", "manifest": "manifest", "book_bytes": "Book の内容", "model_bytes": "fallback model の内容" },
  "戻り値": { "string": "公開したディレクトリの名前（id@version）" },
  "副作用": "root の下に staging と bundles を作る。champion の pointer は変えない",
  "エラー": { "std::invalid_argument": "検査に失敗（checksum 不一致・非互換・同名の既存）" }
}
*/
std::string publish_bundle(const fs::path& root, const BundleManifest& manifest,
                           const std::string& book_bytes, const std::string& model_bytes) {
    check_file_name(manifest.book.file);
    check_file_name(manifest.fallback_model.file);
    if (sha256_of(book_bytes) != manifest.book.checksum || sha256_of(model_bytes) != manifest.fallback_model.checksum) {
        throw std::invalid_argument("opening bundle: 成果物の checksum が manifest と一致しません");
    }
    if (manifest.fallback_book_checksum != manifest.book.checksum) {
        throw std::invalid_argument("opening bundle: fallback model が別の book に紐づいています（非互換）");
    }
    const std::string name = bundle_name_of(manifest);
    const fs::path final_dir = root / "bundles" / name;
    if (fs::exists(final_dir)) {
        throw std::invalid_argument("opening bundle: 同じ id@version の bundle が既にあります（不変）");
    }

    // staging に書いて、読み直しの検査に通してから公開する
    const fs::path stage_dir = root / "staging" / name;
    fs::remove_all(stage_dir);
    fs::create_directories(stage_dir);
    write_file_atomic(stage_dir / manifest.book.file, book_bytes);
    write_file_atomic(stage_dir / manifest.fallback_model.file, model_bytes);
    write_file_atomic(stage_dir / "manifest.json", manifest_to_json(manifest));
    try {
        (void)load_bundle_dir(stage_dir);
    } catch (...) {
        fs::remove_all(stage_dir);
        throw;
    }
    fs::create_directories(root / "bundles");
    fs::rename(stage_dir, final_dir);
    return name;
}

/*
{
  "責務": { "load_bundle_dir": "bundle ディレクトリを読み、manifest・checksum・互換性を全て検査する（fail closed）（#289）" },
  "処理": [
    "manifest を読み、形式を検査する",
    "book と model のファイルを読み、manifest の checksum と一致することを確認する（欠落・改ざんは拒否）",
    "fallback_book_checksum が book の checksum と一致することを確認する"
  ],
  "引数": { "dir": "bundle ディレクトリ" },
  "戻り値": { "LoadedBundle": "検査済みの bundle" },
  "エラー": { "std::invalid_argument": "欠落・checksum 不一致・非互換・形式不正のいずれか" }
}
*/
LoadedBundle load_bundle_dir(const fs::path& dir) {
    LoadedBundle loaded;
    const std::string manifest_text = read_file(dir / "manifest.json");
    loaded.manifest = parse_manifest(manifest_text);
    loaded.manifest_fingerprint = manifest_fingerprint(loaded.manifest);
    loaded.book_bytes = read_file(dir / loaded.manifest.book.file);
    loaded.model_bytes = read_file(dir / loaded.manifest.fallback_model.file);
    if (sha256_of(loaded.book_bytes) != loaded.manifest.book.checksum) {
        throw std::invalid_argument("opening bundle: book の checksum が一致しません");
    }
    if (sha256_of(loaded.model_bytes) != loaded.manifest.fallback_model.checksum) {
        throw std::invalid_argument("opening bundle: model の checksum が一致しません");
    }
    if (loaded.manifest.fallback_book_checksum != loaded.manifest.book.checksum) {
        throw std::invalid_argument("opening bundle: fallback model が book と非互換です");
    }
    return loaded;
}

/*
{
  "責務": { "promote_champion": "検査済みの bundle を champion にする。pointer を atomic に切り替え、旧 pointer を履歴に残す（#289）" },
  "処理": [
    "bundles/<id>@<version> を load_bundle_dir で検査する。失敗なら pointer を変えない",
    "現在の pointer があれば履歴に追加する（履歴も atomic に書く）",
    "champion.json を一時ファイルに書き、rename で差し替える"
  ],
  "引数": { "root": "保存先のルート", "bundle_name": "id@version" },
  "戻り値": { "なし": "" },
  "副作用": "champion.json と history.json を更新する",
  "エラー": { "std::invalid_argument": "bundle が存在しない・検査に失敗する時" }
}
*/
void promote_champion(const fs::path& root, const std::string& bundle_name) {
    const fs::path dir = root / "bundles" / bundle_name;
    if (!fs::exists(dir)) {
        throw std::invalid_argument("opening bundle: bundle が存在しません: " + bundle_name);
    }
    const LoadedBundle loaded = load_bundle_dir(dir);
    if (bundle_name_of(loaded.manifest) != bundle_name) {
        throw std::invalid_argument("opening bundle: bundle 名と manifest が一致しません");
    }

    // 旧 pointer を履歴に残す（履歴の書き込みが先。pointer は最後に切り替える）
    std::string history_entries;
    if (fs::exists(root / "champion.json")) {
        const JsonValue current = parse_json_strict(read_file(root / "champion.json"));
        const auto [old_name, old_fp] = read_pointer(current);
        if (fs::exists(root / "history.json")) {
            const JsonValue h = parse_json_strict(read_file(root / "history.json"));
            const JsonValue* entries = h.find("entries");
            if (entries == nullptr || entries->kind != JsonValue::Kind::Array) {
                throw std::invalid_argument("opening bundle: 履歴の形式が不正です");
            }
            for (const auto& e : entries->array) {
                const auto [n, f] = read_pointer(e);
                history_entries += (history_entries.empty() ? "" : ",") + pointer_json(n, f);
            }
        }
        history_entries += (history_entries.empty() ? "" : ",") + pointer_json(old_name, old_fp);
    }
    write_file_atomic(root / "history.json", "{\"format\":" + json_quote(kBundleHistoryFormat) +
                                                  ",\"entries\":[" + history_entries + "]}\n");
    write_file_atomic(root / "champion.json", pointer_json(bundle_name, loaded.manifest_fingerprint) + "\n");
}

/*
{
  "責務": { "load_champion": "champion の pointer を読み、対応する bundle を検査して返す。silent fallback はしない（#289）" },
  "処理": [
    "champion.json を読む。無ければ例外",
    "pointer の bundle を load_bundle_dir で検査する",
    "manifest の fingerprint が pointer と一致することを確認する（入れ替えの検出）"
  ],
  "引数": { "root": "保存先のルート" },
  "戻り値": { "LoadedBundle": "champion の bundle" },
  "エラー": { "std::invalid_argument": "pointer が無い・bundle が壊れている・fingerprint が違う時" }
}
*/
LoadedBundle load_champion(const fs::path& root) {
    if (!fs::exists(root / "champion.json")) {
        throw std::invalid_argument("opening bundle: champion がありません");
    }
    const JsonValue pointer = parse_json_strict(read_file(root / "champion.json"));
    const auto [name, fingerprint] = read_pointer(pointer);
    const fs::path dir = root / "bundles" / name;
    if (!fs::exists(dir)) {
        throw std::invalid_argument("opening bundle: champion の bundle がありません（fallback はしません）");
    }
    LoadedBundle loaded = load_bundle_dir(dir);
    if (loaded.manifest_fingerprint != fingerprint) {
        throw std::invalid_argument("opening bundle: manifest が pointer と一致しません");
    }
    return loaded;
}

/*
{
  "責務": { "rollback_champion": "履歴の直前の champion に戻す（pointer を atomic に戻す）（#289）" },
  "処理": [
    "履歴の最後の pointer を取り、その bundle を検査する。失敗なら何も変えない",
    "履歴から取り除いたものを champion.json に反映し、現在の pointer を履歴へ移さない（戻した分は履歴から外す）"
  ],
  "引数": { "root": "保存先のルート" },
  "戻り値": { "なし": "" },
  "副作用": "champion.json と history.json を更新する",
  "エラー": { "std::invalid_argument": "履歴が空、または戻し先の bundle が検査に通らない時" }
}
*/
void rollback_champion(const fs::path& root) {
    if (!fs::exists(root / "history.json")) {
        throw std::invalid_argument("opening bundle: 戻す履歴がありません");
    }
    const JsonValue h = parse_json_strict(read_file(root / "history.json"));
    const JsonValue* entries = h.find("entries");
    if (entries == nullptr || entries->kind != JsonValue::Kind::Array || entries->array.empty()) {
        throw std::invalid_argument("opening bundle: 戻す履歴がありません");
    }
    const auto [name, fingerprint] = read_pointer(entries->array.back());
    const LoadedBundle loaded = load_bundle_dir(root / "bundles" / name);
    if (loaded.manifest_fingerprint != fingerprint) {
        throw std::invalid_argument("opening bundle: 戻し先の manifest が履歴と一致しません");
    }
    // 履歴の末尾を外し、champion を戻す（書き込みの順序は pointer を先にして、失敗時は履歴を残す）
    std::string remaining;
    for (std::size_t i = 0; i + 1 < entries->array.size(); ++i) {
        const auto [n, f] = read_pointer(entries->array[i]);
        remaining += (remaining.empty() ? "" : ",") + pointer_json(n, f);
    }
    write_file_atomic(root / "champion.json", pointer_json(name, fingerprint) + "\n");
    write_file_atomic(root / "history.json", "{\"format\":" + json_quote(kBundleHistoryFormat) +
                                                  ",\"entries\":[" + remaining + "]}\n");
}

}  // namespace kadoka::othello::opening_bundle
