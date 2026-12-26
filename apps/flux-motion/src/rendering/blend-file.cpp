#include "blend-file.h"
#include "blend-mesh.h"
#include "blend-text.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSaveFile>

#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <set>
#include <limits>
#include <memory>
#include <unordered_map>
#include <unordered_set>

/* The .blend format, as far as it is used here:
 *
 * A header ("BLENDER" ...) is followed by blocks. Each block has a 4-letter
 * code, the memory address its data had when saved, a struct index (SDNA)
 * and the data. ID blocks (objects "OB", meshes "ME", materials "MA",
 * images "IM", scenes "SC", collections "GR") are followed by the DATA
 * blocks they own: arrays, list items, embedded node trees. A pointer to an
 * ID is looked up among all ID blocks; any other pointer only among the DATA
 * blocks of the ID that holds it, because Blender reuses memory while it
 * saves and the same address can appear under several IDs.
 *
 * The DNA1 block describes every struct: its fields with their types, names
 * (with "*" for pointers and "[n]" for arrays) and sizes. Fields are found
 * by name, so the reader follows whatever layout the saving Blender had. */
namespace fxm::object3d::blend {
namespace {

constexpr double kPi = 3.14159265358979323846;
/* Uncompressed scenes larger than this are refused. */
constexpr std::size_t kMaxFileBytes = std::size_t(3) << 30;
constexpr int kObjectMesh = 1;           /* Object.type OB_MESH */
constexpr int kObjectFont = 4;           /* OB_FONT */
constexpr int kObjectLight = 10;         /* OB_LAMP */
constexpr int kObjectCamera = 11;        /* OB_CAMERA */
constexpr int kModifierRender = 1 << 1;  /* ModifierData.mode */
constexpr int kConstraintOff = 1 << 9;   /* bConstraint.flag */
constexpr int kObjectHideRender = 1 << 2; /* Object.restrictflag */
constexpr int kCollectionHideRender = 1 << 3; /* Collection.flag */
constexpr int kLegacyFaceSmooth = 1 << 0;  /* MPoly.flag ME_SMOOTH */
constexpr int kLegacyAutoSmooth = 1 << 5;  /* Mesh.flag ME_AUTOSMOOTH */
constexpr int kLegacyEdgeSharp = 1 << 9;   /* MEdge.flag ME_SHARP */

/* CustomData layer types used (stable values of eCustomDataType). */
constexpr int kCdMVert = 0;
constexpr int kCdMEdge = 3;
constexpr int kCdPropFloat = 10;
constexpr int kCdPropInt32x2 = 46;
constexpr int kCdPropInt32 = 11;
constexpr int kCdMLoopUV = 16;
constexpr int kCdMPoly = 25;
constexpr int kCdMLoop = 26;
constexpr int kCdPropFloat3 = 48;
constexpr int kCdPropFloat2 = 49;
constexpr int kCdPropBool = 50;

/* Attribute storage (Blender 5.x): AttrStorageType and AttrDomain. */
constexpr int kAttrFloat2 = 6; /* AttrType::Float2 */
constexpr int kStorageArray = 0;
constexpr int kStorageSingle = 1;
constexpr int kDomainPoint = 0;
constexpr int kDomainEdge = 1;
constexpr int kDomainFace = 2;
constexpr int kDomainCorner = 3;

std::uint32_t block_code(const char *text)
{
    std::uint32_t code = 0;
    for (int i = 0; i < 4 && text[i]; ++i)
        code |= static_cast<std::uint32_t>(static_cast<unsigned char>(text[i])) << (8 * i);
    return code;
}

const std::uint32_t kCodeData = block_code("DATA");
const std::uint32_t kCodeEnd = block_code("ENDB");
const std::uint32_t kCodeDna = block_code("DNA1");
const std::uint32_t kCodeObject = block_code("OB");
const std::uint32_t kCodeMesh = block_code("ME");
const std::uint32_t kCodeMaterial = block_code("MA");
const std::uint32_t kCodeImage = block_code("IM");
const std::uint32_t kCodeCurve = block_code("CU");
const std::uint32_t kCodeFont = block_code("VF");
const std::uint32_t kCodeScene = block_code("SC");
const std::uint32_t kCodeGlobal = block_code("GLOB");

/* ---- decompression ---- */

bool grow(std::vector<char> &out, std::string &error)
{
    if (out.size() >= kMaxFileBytes) {
        error = "The scene is too large.";
        return false;
    }
    out.resize(std::min(kMaxFileBytes, out.size() * 2));
    return true;
}

bool inflate_gzip(const QByteArray &in, std::vector<char> &out, std::string &error)
{
    z_stream stream {};
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) {
        error = "The compressed scene could not be read.";
        return false;
    }
    out.assign(std::max<std::size_t>(std::size_t(1) << 20,
                                     static_cast<std::size_t>(in.size()) * 4), 0);
    std::size_t consumed = 0, produced = 0;
    bool ok = false;
    for (;;) {
        if (produced == out.size() && !grow(out, error))
            break;
        const std::size_t in_left = static_cast<std::size_t>(in.size()) - consumed;
        const std::size_t out_left = out.size() - produced;
        stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.constData() + consumed));
        stream.avail_in = static_cast<uInt>(std::min<std::size_t>(in_left, 1u << 30));
        stream.next_out = reinterpret_cast<Bytef *>(out.data() + produced);
        stream.avail_out = static_cast<uInt>(std::min<std::size_t>(out_left, 1u << 30));
        const uInt avail_in = stream.avail_in, avail_out = stream.avail_out;
        const int result = inflate(&stream, Z_NO_FLUSH);
        consumed += avail_in - stream.avail_in;
        produced += avail_out - stream.avail_out;
        if (result == Z_STREAM_END) {
            ok = true;
            break;
        }
        if (result != Z_OK && result != Z_BUF_ERROR) {
            error = "The compressed scene is damaged.";
            break;
        }
        if (avail_in == stream.avail_in && avail_out == stream.avail_out &&
            produced < out.size()) {
            error = "The compressed scene is incomplete.";
            break;
        }
    }
    inflateEnd(&stream);
    out.resize(produced);
    return ok;
}

bool decompress_zstd(const QByteArray &in, std::vector<char> &out, std::string &error)
{
    ZSTD_DStream *stream = ZSTD_createDStream();
    if (!stream) {
        error = "The compressed scene could not be read.";
        return false;
    }
    ZSTD_initDStream(stream);
    ZSTD_inBuffer input {in.constData(), static_cast<std::size_t>(in.size()), 0};
    out.assign(std::max<std::size_t>(std::size_t(1) << 20,
                                     static_cast<std::size_t>(in.size()) * 5), 0);
    std::size_t produced = 0;
    bool ok = false;
    /* Blender writes several frames and a skippable seek table. */
    for (;;) {
        if (produced == out.size() && !grow(out, error))
            break;
        ZSTD_outBuffer output {out.data() + produced, out.size() - produced, 0};
        const std::size_t before = input.pos;
        const std::size_t result = ZSTD_decompressStream(stream, &output, &input);
        if (ZSTD_isError(result)) {
            error = "The compressed scene is damaged.";
            break;
        }
        produced += output.pos;
        if (input.pos == input.size && result == 0) {
            ok = true;
            break;
        }
        if (output.pos == 0 && input.pos == before && produced < out.size()) {
            error = "The compressed scene is incomplete.";
            break;
        }
    }
    ZSTD_freeDStream(stream);
    out.resize(produced);
    return ok;
}

/* ---- file, DNA and views ---- */

struct Field {
    int type = 0;
    std::size_t offset = 0;
    std::size_t size = 0; /* all elements */
    int count = 1;
    bool pointer = false;
};

struct Struct {
    int type = 0;
    std::size_t size = 0;
    std::unordered_map<std::string, Field> fields;
};

struct Block {
    std::uint32_t code = 0;
    int sdna = 0;
    std::uint64_t address = 0;
    std::size_t offset = 0;
    std::size_t length = 0;
    std::size_t count = 0;
    int scope = -1; /* the ID block that owns it (itself for an ID) */
};

class View;

class File {
public:
    bool open(const QString &path, std::string &error);

    const Block *find(std::uint64_t address, int scope) const
    {
        if (!address)
            return nullptr;
        if (scope >= 0) {
            auto owner = owned_.find(scope);
            if (owner != owned_.end()) {
                auto it = owner->second.find(address);
                if (it != owner->second.end())
                    return &blocks[static_cast<std::size_t>(it->second)];
            }
        }
        auto it = ids_.find(address);
        return it != ids_.end() ? &blocks[static_cast<std::size_t>(it->second)] : nullptr;
    }
    int struct_index(const char *name) const
    {
        auto it = struct_by_name_.find(name);
        return it != struct_by_name_.end() ? it->second : -1;
    }
    const Struct *struct_at(int index) const
    {
        return index >= 0 && static_cast<std::size_t>(index) < structs_.size()
            ? &structs_[static_cast<std::size_t>(index)] : nullptr;
    }
    const std::string &type_name(int type) const { return types_[static_cast<std::size_t>(type)]; }
    std::size_t type_size(int type) const { return type_sizes_[static_cast<std::size_t>(type)]; }
    std::string struct_name(int index) const
    {
        const Struct *s = struct_at(index);
        return s ? types_[static_cast<std::size_t>(s->type)] : std::string();
    }
    int block_index(const Block *block) const
    {
        return static_cast<int>(block - blocks.data());
    }

    View view(const Block &block) const;
    View element(const Block &block, int struct_index, std::size_t index) const;

    template <typename T>
    T raw(std::size_t at) const
    {
        T value {};
        if (at + sizeof(T) <= bytes.size())
            std::memcpy(&value, bytes.data() + at, sizeof(T));
        return value;
    }
    std::uint64_t pointer_at(std::size_t at) const
    {
        return pointer_size == 8 ? raw<std::uint64_t>(at) : raw<std::uint32_t>(at);
    }
    /* Text of a char array block (a name pointer), up to its NUL. */
    std::string block_text(const Block *block) const
    {
        if (!block)
            return {};
        const char *begin = bytes.data() + block->offset;
        const char *end = static_cast<const char *>(std::memchr(begin, 0, block->length));
        return std::string(begin, end ? end : begin + block->length);
    }

    std::vector<char> bytes;
    std::vector<Block> blocks;
    /* Textures the materials name that were not found or not readable. */
    mutable std::set<std::string> missing_images;
    int version = 0; /* 293, 402, 503 ... */
    std::size_t pointer_size = 8;
    QString path;
    QDir dir;

private:
    bool read_dna(const Block &block, std::string &error);

    std::vector<std::string> types_;
    std::vector<std::size_t> type_sizes_;
    std::vector<Struct> structs_;
    std::unordered_map<std::string, int> struct_by_name_;
    std::unordered_map<std::uint64_t, int> ids_;
    std::unordered_map<int, std::unordered_map<std::uint64_t, int>> owned_;
};

/* A struct inside the file: fields are read by name. */
class View {
public:
    View() = default;
    View(const File *file, int struct_index, std::size_t at, std::size_t end, int scope)
        : file_(file), struct_(file->struct_at(struct_index)), index_(struct_index),
          at_(at), end_(end), scope_(scope)
    {
        if (struct_ && at_ + struct_->size > end_)
            struct_ = nullptr; /* the block is too small for the struct */
    }

    explicit operator bool() const { return struct_ != nullptr; }
    int scope() const { return scope_; }
    std::size_t at() const { return at_; }
    std::string struct_name() const { return file_ ? file_->struct_name(index_) : std::string(); }

    const Field *field(const char *name) const
    {
        if (!struct_)
            return nullptr;
        auto it = struct_->fields.find(name);
        return it != struct_->fields.end() ? &it->second : nullptr;
    }
    bool has(const char *name) const { return field(name) != nullptr; }

    double number(const char *name, double fallback = 0.0, int index = 0) const
    {
        const Field *f = field(name);
        if (!f || f->pointer || index < 0 || index >= f->count)
            return fallback;
        const std::size_t element = f->size / static_cast<std::size_t>(f->count);
        const std::size_t at = at_ + f->offset + element * static_cast<std::size_t>(index);
        const std::string &type = file_->type_name(f->type);
        if (type == "float") return file_->raw<float>(at);
        if (type == "double") return file_->raw<double>(at);
        if (type == "int" || type == "int32_t") return file_->raw<std::int32_t>(at);
        if (type == "uint" || type == "uint32_t") return file_->raw<std::uint32_t>(at);
        if (type == "short" || type == "int16_t") return file_->raw<std::int16_t>(at);
        if (type == "ushort" || type == "uint16_t") return file_->raw<std::uint16_t>(at);
        if (type == "char" || type == "uchar" || type == "uint8_t" || type == "bool")
            return file_->raw<std::uint8_t>(at);
        if (type == "int8_t") return file_->raw<std::int8_t>(at);
        if (type == "int64_t") return static_cast<double>(file_->raw<std::int64_t>(at));
        if (type == "uint64_t") return static_cast<double>(file_->raw<std::uint64_t>(at));
        return fallback;
    }
    int integer(const char *name, int fallback = 0) const
    {
        return static_cast<int>(number(name, fallback));
    }
    std::uint64_t pointer(const char *name, int index = 0) const
    {
        const Field *f = field(name);
        if (!f || !f->pointer || index < 0 || index >= f->count)
            return 0;
        return file_->pointer_at(at_ + f->offset + file_->pointer_size * static_cast<std::size_t>(index));
    }
    std::string text(const char *name) const
    {
        const Field *f = field(name);
        if (!f || f->pointer)
            return {};
        const char *begin = file_->bytes.data() + at_ + f->offset;
        const char *end = static_cast<const char *>(std::memchr(begin, 0, f->size));
        return std::string(begin, end ? end : begin + f->size);
    }
    std::array<double, 4> floats4(const char *name, std::array<double, 4> fallback) const
    {
        const Field *f = field(name);
        if (!f || f->count < 1)
            return fallback;
        for (int i = 0; i < std::min(4, f->count); ++i)
            fallback[static_cast<std::size_t>(i)] = number(name, 0.0, i);
        return fallback;
    }
    /* One element of an embedded struct array. */
    View element_of(const char *name, int index) const
    {
        const Field *f = field(name);
        if (!f || f->pointer || index < 0 || index >= f->count)
            return {};
        const std::size_t size = f->size / static_cast<std::size_t>(f->count);
        const std::size_t at = at_ + f->offset + size * static_cast<std::size_t>(index);
        return View(file_, file_->struct_index(file_->type_name(f->type).c_str()),
                    at, at + size, scope_);
    }
    /* An embedded struct field. */
    View sub(const char *name) const
    {
        const Field *f = field(name);
        if (!f || f->pointer)
            return {};
        return View(file_, file_->struct_index(file_->type_name(f->type).c_str()),
                    at_ + f->offset, at_ + f->offset + f->size, scope_);
    }
    const Block *target(const char *name, int index = 0) const
    {
        return file_ ? file_->find(pointer(name, index), scope_) : nullptr;
    }
    /* Follows a pointer to the struct its block holds. */
    View deref(const char *name, int index = 0) const
    {
        const Block *block = target(name, index);
        return block ? file_->view(*block) : View();
    }
    std::string id_name() const
    {
        const std::string name = sub("id").text("name");
        return name.size() > 2 ? name.substr(2) : std::string();
    }

private:
    const File *file_ = nullptr;
    const Struct *struct_ = nullptr;
    int index_ = -1;
    std::size_t at_ = 0, end_ = 0;
    int scope_ = -1;
};

View File::view(const Block &block) const
{
    return View(this, block.sdna, block.offset, block.offset + block.length, block.scope);
}

View File::element(const Block &block, int index_of_struct, std::size_t index) const
{
    const Struct *s = struct_at(index_of_struct);
    if (!s || s->size == 0)
        return {};
    const std::size_t at = block.offset + s->size * index;
    if (at + s->size > block.offset + block.length)
        return {};
    return View(this, index_of_struct, at, block.offset + block.length, block.scope);
}

bool File::open(const QString &file_path, std::string &error)
{
    path = file_path;
    dir = QFileInfo(file_path).absoluteDir();
    QByteArray raw_file;
    {
        QFile file(file_path);
        if (!file.open(QIODevice::ReadOnly)) {
            error = "The scene file could not be opened.";
            return false;
        }
        raw_file = file.readAll();
    }
    if (raw_file.size() >= 2 && static_cast<unsigned char>(raw_file[0]) == 0x1F &&
        static_cast<unsigned char>(raw_file[1]) == 0x8B) {
        if (!inflate_gzip(raw_file, bytes, error))
            return false;
    } else if (raw_file.size() >= 4 && static_cast<unsigned char>(raw_file[0]) == 0x28 &&
               static_cast<unsigned char>(raw_file[1]) == 0xB5 &&
               static_cast<unsigned char>(raw_file[2]) == 0x2F &&
               static_cast<unsigned char>(raw_file[3]) == 0xFD) {
        if (!decompress_zstd(raw_file, bytes, error))
            return false;
    } else {
        bytes.assign(raw_file.constData(), raw_file.constData() + raw_file.size());
    }
    raw_file.clear();

    if (bytes.size() < 12 || std::memcmp(bytes.data(), "BLENDER", 7) != 0) {
        error = "The file is not a Blender scene.";
        return false;
    }
    auto digit = [&](std::size_t i) { return bytes[i] >= '0' && bytes[i] <= '9'; };
    std::size_t pos = 0;
    bool large_blocks = false;
    if (digit(7) && digit(8)) {
        /* Blender 5.0 and later: "BLENDER17-01v0500". */
        const std::size_t header = static_cast<std::size_t>((bytes[7] - '0') * 10 + (bytes[8] - '0'));
        if (header < 17 || bytes.size() < header || bytes[9] != '-' || bytes[12] != 'v') {
            error = bytes.size() >= 13 && bytes[12] == 'V'
                ? "Big-endian Blender files are not supported."
                : "The Blender file header is not recognised.";
            return false;
        }
        const int format = (bytes[10] - '0') * 10 + (bytes[11] - '0');
        if (format != 1) {
            error = "This Blender file format is newer than Flux Motion can read.";
            return false;
        }
        version = std::atoi(std::string(bytes.data() + 13, 4).c_str());
        pointer_size = 8;
        large_blocks = true;
        pos = header;
    } else {
        if (bytes[7] != '_' && bytes[7] != '-') {
            error = "The Blender file header is not recognised.";
            return false;
        }
        if (bytes[8] != 'v') {
            error = "Big-endian Blender files are not supported.";
            return false;
        }
        pointer_size = bytes[7] == '-' ? 8 : 4;
        version = std::atoi(std::string(bytes.data() + 9, 3).c_str());
        pos = 12;
    }
    if (version > 0 && version < 263) {
        error = "Scenes saved before Blender 2.63 are not supported.";
        return false;
    }

    const std::size_t head = large_blocks ? 32 : (pointer_size == 8 ? 24 : 20);
    int scope = -1;
    const Block *dna = nullptr;
    while (pos + head <= bytes.size()) {
        Block block;
        block.code = raw<std::uint32_t>(pos);
        std::int64_t length = 0, count = 0;
        if (large_blocks) {
            block.sdna = raw<std::int32_t>(pos + 4);
            block.address = raw<std::uint64_t>(pos + 8);
            length = raw<std::int64_t>(pos + 16);
            count = raw<std::int64_t>(pos + 24);
        } else {
            length = raw<std::int32_t>(pos + 4);
            block.address = pointer_at(pos + 8);
            block.sdna = raw<std::int32_t>(pos + 8 + pointer_size);
            count = raw<std::int32_t>(pos + 12 + pointer_size);
        }
        pos += head;
        if (block.code == kCodeEnd)
            break;
        if (length < 0 || count < 0 || static_cast<std::uint64_t>(length) > bytes.size() - pos) {
            error = "The Blender file is damaged.";
            return false;
        }
        block.offset = pos;
        block.length = static_cast<std::size_t>(length);
        block.count = static_cast<std::size_t>(count);
        pos += block.length;
        const int index = static_cast<int>(blocks.size());
        if (block.code == kCodeData) {
            block.scope = scope;
        } else {
            scope = index;
            block.scope = index;
            ids_.emplace(block.address, index);
        }
        blocks.push_back(block);
    }
    for (const Block &block : blocks) {
        if (block.code == kCodeData && block.scope >= 0)
            owned_[block.scope].emplace(block.address, static_cast<int>(&block - blocks.data()));
        if (block.code == kCodeDna)
            dna = &block;
    }
    if (!dna) {
        error = "The Blender file has no struct description.";
        return false;
    }
    return read_dna(*dna, error);
}

bool File::read_dna(const Block &block, std::string &error)
{
    const std::size_t base = block.offset, end = block.offset + block.length;
    std::size_t p = base;
    auto fail = [&]() {
        error = "The Blender file's struct description is damaged.";
        return false;
    };
    /* Alignment counts from the start of the block, which a 17-byte header
     * no longer keeps on a multiple of four. */
    auto align = [&]() { p = base + ((p - base + 3) & ~std::size_t(3)); };
    auto tag = [&](const char *text) {
        if (p + 4 > end || std::memcmp(bytes.data() + p, text, 4) != 0)
            return false;
        p += 4;
        return true;
    };
    auto strings = [&](std::vector<std::string> &out) {
        if (p + 4 > end)
            return false;
        const std::int32_t count = raw<std::int32_t>(p);
        p += 4;
        if (count < 0 || count > 1000000)
            return false;
        out.reserve(static_cast<std::size_t>(count));
        for (std::int32_t i = 0; i < count; ++i) {
            const char *begin = bytes.data() + p;
            const char *zero = static_cast<const char *>(std::memchr(begin, 0, end - p));
            if (!zero)
                return false;
            out.emplace_back(begin, zero);
            p += static_cast<std::size_t>(zero - begin) + 1;
        }
        align();
        return true;
    };
    std::vector<std::string> names;
    if (!tag("SDNA") || !tag("NAME") || !strings(names) || !tag("TYPE") || !strings(types_))
        return fail();
    if (!tag("TLEN") || p + 2 * types_.size() > end)
        return fail();
    for (std::size_t i = 0; i < types_.size(); ++i)
        type_sizes_.push_back(static_cast<std::uint16_t>(raw<std::int16_t>(p + 2 * i)));
    p += 2 * types_.size();
    align();
    if (!tag("STRC") || p + 4 > end)
        return fail();
    const std::int32_t struct_count = raw<std::int32_t>(p);
    p += 4;
    if (struct_count < 0 || struct_count > 100000)
        return fail();
    for (std::int32_t s = 0; s < struct_count; ++s) {
        if (p + 4 > end)
            return fail();
        Struct out;
        out.type = raw<std::int16_t>(p);
        const int field_count = raw<std::int16_t>(p + 2);
        p += 4;
        if (out.type < 0 || static_cast<std::size_t>(out.type) >= types_.size() ||
            field_count < 0 || p + 4 * static_cast<std::size_t>(field_count) > end)
            return fail();
        out.size = type_sizes_[static_cast<std::size_t>(out.type)];
        std::size_t offset = 0;
        for (int f = 0; f < field_count; ++f) {
            const int type = raw<std::int16_t>(p);
            const int name_index = raw<std::int16_t>(p + 2);
            p += 4;
            if (type < 0 || static_cast<std::size_t>(type) >= types_.size() || name_index < 0 ||
                static_cast<std::size_t>(name_index) >= names.size())
                return fail();
            const std::string &raw_name = names[static_cast<std::size_t>(name_index)];
            Field field;
            field.type = type;
            field.offset = offset;
            field.pointer = raw_name.find('*') != std::string::npos;
            std::string clean;
            for (std::size_t i = 0; i < raw_name.size(); ++i) {
                const char c = raw_name[i];
                if (c == '[') {
                    const std::size_t close = raw_name.find(']', i);
                    const int n = std::atoi(raw_name.c_str() + i + 1);
                    field.count *= std::max(1, n);
                    if (close == std::string::npos)
                        break;
                    i = close;
                } else if (c != '*' && c != '(' && c != ')') {
                    clean.push_back(c);
                }
            }
            field.size = (field.pointer ? pointer_size : type_sizes_[static_cast<std::size_t>(type)]) *
                         static_cast<std::size_t>(field.count);
            offset += field.size;
            out.fields.emplace(clean, field);
        }
        struct_by_name_.emplace(types_[static_cast<std::size_t>(out.type)],
                                static_cast<int>(structs_.size()));
        structs_.push_back(std::move(out));
    }
    return true;
}

/* Items of a ListBase, each in its own block. */
template <typename Fn>
void for_each_item(const File &file, const View &list, Fn &&fn)
{
    std::uint64_t address = list.pointer("first");
    std::unordered_set<std::uint64_t> seen;
    while (address && seen.insert(address).second && seen.size() < 1000000) {
        const Block *block = file.find(address, list.scope());
        if (!block)
            break;
        const View item = file.view(*block);
        if (!item)
            break;
        fn(item, address);
        /* Modifiers keep their links in an embedded ModifierData. */
        address = item.has("next") ? item.pointer("next") : item.sub("modifier").pointer("next");
    }
}

/* ---- maths ---- */

double determinant3(const M4 &m)
{
    return m.m[0][0] * (m.m[1][1] * m.m[2][2] - m.m[1][2] * m.m[2][1]) -
           m.m[0][1] * (m.m[1][0] * m.m[2][2] - m.m[1][2] * m.m[2][0]) +
           m.m[0][2] * (m.m[1][0] * m.m[2][1] - m.m[1][1] * m.m[2][0]);
}

using M3 = std::array<std::array<double, 3>, 3>;

M3 multiply3(const M3 &a, const M3 &b)
{
    M3 r {};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                r[i][j] += a[i][k] * b[k][j];
    return r;
}

M3 axis_rotation(int axis, double angle)
{
    const double c = std::cos(angle), s = std::sin(angle);
    switch (axis) {
    case 0: return {{{1, 0, 0}, {0, c, -s}, {0, s, c}}};
    case 1: return {{{c, 0, s}, {0, 1, 0}, {-s, 0, c}}};
    default: return {{{c, -s, 0}, {s, c, 0}, {0, 0, 1}}};
    }
}

/* Blender's Euler orders: the first named axis turns first. */
M3 euler_matrix(const std::array<double, 4> &angles, int rotmode)
{
    static const int orders[6][3] = {
        {0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    const int *order = orders[std::clamp(rotmode, 1, 6) - 1];
    M3 r = axis_rotation(order[0], angles[static_cast<std::size_t>(order[0])]);
    r = multiply3(axis_rotation(order[1], angles[static_cast<std::size_t>(order[1])]), r);
    return multiply3(axis_rotation(order[2], angles[static_cast<std::size_t>(order[2])]), r);
}

M3 quaternion_matrix(std::array<double, 4> q)
{
    double length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (length < 1.0e-12) {
        q = {1, 0, 0, 0};
        length = 1.0;
    }
    const double w = q[0] / length, x = q[1] / length, y = q[2] / length, z = q[3] / length;
    return {{{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
             {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
             {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}}};
}

M3 axis_angle_matrix(const std::array<double, 4> &axis, double angle)
{
    const double length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (length < 1.0e-12)
        return quaternion_matrix({1, 0, 0, 0});
    const double s = std::sin(angle * 0.5) / length;
    return quaternion_matrix({std::cos(angle * 0.5), axis[0] * s, axis[1] * s, axis[2] * s});
}

/* The object's own transform: location, rotation (with its delta) and
 * scale, as Blender composes them. */
M4 local_matrix(const View &object)
{
    const int rotmode = object.integer("rotmode", 1);
    M3 rotation, delta;
    if (rotmode > 0) {
        rotation = euler_matrix(object.floats4("rot", {0, 0, 0, 0}), rotmode);
        delta = euler_matrix(object.floats4("drot", {0, 0, 0, 0}), rotmode);
    } else if (rotmode == -1) {
        rotation = axis_angle_matrix(object.floats4("rotAxis", {0, 1, 0, 0}),
                                     object.number("rotAngle"));
        delta = axis_angle_matrix(object.floats4("drotAxis", {0, 1, 0, 0}),
                                  object.number("drotAngle"));
    } else {
        rotation = quaternion_matrix(object.floats4("quat", {1, 0, 0, 0}));
        delta = quaternion_matrix(object.floats4("dquat", {1, 0, 0, 0}));
    }
    const M3 turn = multiply3(delta, rotation);
    const auto size = object.floats4("size", {1, 1, 1, 0});
    const auto dscale = object.floats4("dscale", {1, 1, 1, 0});
    const auto loc = object.floats4("loc", {0, 0, 0, 0});
    const auto dloc = object.floats4("dloc", {0, 0, 0, 0});
    M4 out;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            out.m[i][j] = turn[i][j] * size[static_cast<std::size_t>(j)] * dscale[static_cast<std::size_t>(j)];
        out.m[i][3] = loc[static_cast<std::size_t>(i)] + dloc[static_cast<std::size_t>(i)];
    }
    return out;
}

/* A float[4][4] field, which Blender stores column by column. */
M4 matrix_field(const View &view, const char *name)
{
    M4 out;
    const Field *f = view.field(name);
    if (!f || f->count != 16)
        return out;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            out.m[r][c] = view.number(name, r == c ? 1.0 : 0.0, c * 4 + r);
    return out;
}

/* Parents' transforms are applied through the parent inverse matrix
 * captured when the parent was set. Constraints and drivers are not
 * evaluated. */
M4 world_matrix(const File &file, const View &object, int depth = 0)
{
    const M4 local = local_matrix(object);
    const Block *parent_block = depth < 64 ? object.target("parent") : nullptr;
    if (!parent_block || parent_block->code != kCodeObject)
        return local;
    const View parent = file.view(*parent_block);
    if (!parent)
        return local;
    return multiply(multiply(world_matrix(file, parent, depth + 1),
                             matrix_field(object, "parentinv")), local);
}

/* Blender: Z up, front view looking along +Y. Title: Y down, Z away from
 * the camera. A rotation, so faces keep their winding. */
std::array<double, 3> to_title(const std::array<double, 3> &p)
{
    return {p[0], -p[2], p[1]};
}

std::uint32_t srgb_colour(const std::array<double, 4> &linear)
{
    auto channel = [](double c) {
        c = std::clamp(std::isfinite(c) ? c : 0.0, 0.0, 1.0);
        const double s = c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
        return static_cast<std::uint32_t>(std::lround(std::clamp(s, 0.0, 1.0) * 255.0));
    };
    return 0xFF000000u | (channel(linear[0]) << 16) | (channel(linear[1]) << 8) | channel(linear[2]);
}

/* ---- meshes ---- */

template <typename T>
bool copy_array(const File &file, const Block *block, std::size_t count,
                std::vector<T> &out, bool single = false)
{
    if (!block)
        return false;
    if (single) {
        if (block->length < sizeof(T))
            return false;
        out.assign(count, file.raw<T>(block->offset));
        return true;
    }
    if (block->length < count * sizeof(T))
        return false;
    out.resize(count);
    if (count)
        std::memcpy(out.data(), file.bytes.data() + block->offset, count * sizeof(T));
    return true;
}

/* Reads one field of every element of a struct array (MVert.co ...). */
template <typename T, std::size_t N>
bool copy_struct_field(const File &file, const Block *block, std::size_t count,
                       const char *field_name, std::vector<std::array<T, N>> &out)
{
    if (!block)
        return false;
    const Struct *s = file.struct_at(block->sdna);
    const View first = file.element(*block, block->sdna, 0);
    const Field *f = first.field(field_name);
    if (!s || !f || f->size < sizeof(T) * N || block->length < s->size * count)
        return false;
    out.resize(count);
    for (std::size_t i = 0; i < count; ++i)
        std::memcpy(out[i].data(), file.bytes.data() + block->offset + s->size * i + f->offset,
                    sizeof(T) * N);
    return true;
}

struct Layer {
    int type = -1;
    std::string name;
    const Block *data = nullptr;
    int active_render = 0;
};

std::vector<Layer> custom_data_layers(const File &file, const View &mesh, const char *name)
{
    std::vector<Layer> out;
    const View data = mesh.sub(name);
    const int count = data.integer("totlayer");
    const Block *layers = data.target("layers");
    const int layer_struct = file.struct_index("CustomDataLayer");
    if (!layers || count <= 0 || layer_struct < 0)
        return out;
    for (int i = 0; i < count; ++i) {
        const View layer = file.element(*layers, layer_struct, static_cast<std::size_t>(i));
        if (!layer)
            break;
        Layer item;
        item.type = layer.integer("type", -1);
        item.name = layer.text("name");
        item.data = layer.target("data");
        item.active_render = layer.integer("active_rnd");
        out.push_back(item);
    }
    return out;
}

struct Attribute {
    std::string name;
    int type = -1, domain = -1;
    bool single = false;
    const Block *data = nullptr;
};

std::vector<Attribute> storage_attributes(const File &file, const View &mesh)
{
    std::vector<Attribute> out;
    const View storage = mesh.sub("attribute_storage");
    const int count = storage.integer("dna_attributes_num");
    const Block *array = storage.target("dna_attributes");
    const int attribute_struct = file.struct_index("Attribute");
    if (!array || count <= 0 || attribute_struct < 0)
        return out;
    for (int i = 0; i < count; ++i) {
        const View a = file.element(*array, attribute_struct, static_cast<std::size_t>(i));
        if (!a)
            break;
        Attribute item;
        item.name = file.block_text(a.target("name"));
        item.type = a.integer("data_type", -1);
        item.domain = a.integer("domain", -1);
        const int storage_type = a.integer("storage_type", -1);
        const View holder = a.deref("data");
        if (storage_type == kStorageArray || storage_type == kStorageSingle) {
            item.single = storage_type == kStorageSingle;
            item.data = holder.target("data");
        }
        out.push_back(item);
    }
    return out;
}

void add_creases(RawMesh &out, const std::vector<std::array<std::int32_t, 2>> &edges,
                 const std::vector<float> &crease)
{
    for (std::size_t i = 0; i < edges.size() && i < crease.size(); ++i)
        if (crease[i] > 0.0f)
            out.creases[edge_key(edges[i][0], edges[i][1])] = std::min(crease[i], 1.0f);
}

void add_sharp_edges(RawMesh &out, const std::vector<std::array<std::int32_t, 2>> &edges,
                     const std::vector<std::uint8_t> &sharp)
{
    for (std::size_t i = 0; i < edges.size() && i < sharp.size(); ++i)
        if (sharp[i])
            out.sharp_edges.insert(edge_key(edges[i][0], edges[i][1]));
}

/* Edge creases and sharp edges of Blender 4.x (named layers) and earlier
 * (MEdge). */
void read_creases(const File &file, const View &mesh, RawMesh &out)
{
    const auto count = static_cast<std::size_t>(std::max(0, mesh.integer("totedge")));
    if (!count)
        return;
    std::vector<std::array<std::int32_t, 2>> edges;
    std::vector<float> crease;
    std::vector<std::uint8_t> sharp;
    for (const Layer &layer : custom_data_layers(file, mesh, "edata")) {
        if (layer.type == kCdPropInt32x2 && layer.name == ".edge_verts") {
            copy_array(file, layer.data, count, edges);
        } else if (layer.type == kCdPropFloat && layer.name == "crease_edge") {
            copy_array(file, layer.data, count, crease);
        } else if (layer.type == kCdPropBool && layer.name == "sharp_edge") {
            copy_array(file, layer.data, count, sharp);
        } else if (layer.type == kCdMEdge && layer.data) {
            const int type = layer.data->sdna;
            for (std::size_t i = 0; i < count; ++i) {
                const View e = file.element(*layer.data, type, i);
                if (!e.has("v1"))
                    break;
                const std::uint64_t key = edge_key(e.integer("v1"), e.integer("v2"));
                if (e.integer("flag") & kLegacyEdgeSharp)
                    out.sharp_edges.insert(key);
                const double value = (e.integer("crease") & 0xFF) / 255.0;
                if (value > 0.0)
                    out.creases[key] = static_cast<float>(value);
            }
        }
    }
    add_creases(out, edges, crease);
    add_sharp_edges(out, edges, sharp);
}

RawMesh read_mesh(const File &file, const View &mesh)
{
    RawMesh out;
    const int vert_count = mesh.integer("totvert");
    const int face_count = mesh.integer("totpoly");
    const int corner_count = mesh.integer("totloop");
    if (vert_count < 0 || face_count < 0 || corner_count < 0) {
        out.error = "A mesh is damaged.";
        return out;
    }
    const auto verts = static_cast<std::size_t>(vert_count);
    const auto faces = static_cast<std::size_t>(face_count);
    const auto corners = static_cast<std::size_t>(corner_count);
    if (faces == 0)
        return out;

    bool have_positions = false, have_corners = false, have_offsets = false;
    std::string uv_name;
    /* Blender 5.x keeps generic attributes in an attribute storage. */
    const std::vector<Attribute> attributes = storage_attributes(file, mesh);
    if (!attributes.empty()) {
        uv_name = file.block_text(mesh.target("default_uv_map_attribute"));
        if (uv_name.empty())
            uv_name = file.block_text(mesh.target("active_uv_map_attribute"));
        const Attribute *uv = nullptr;
        for (const Attribute &a : attributes)
            if (a.type == kAttrFloat2 && a.domain == kDomainCorner && !a.name.empty() &&
                a.name[0] != '.' && (!uv || a.name == uv_name))
                uv = &a;
        for (const Attribute &a : attributes) {
            if (a.name == "position" && a.domain == kDomainPoint)
                have_positions = copy_array(file, a.data, verts, out.positions, a.single);
            else if (a.name == ".corner_vert" && a.domain == kDomainCorner)
                have_corners = copy_array(file, a.data, corners, out.corner_verts, a.single);
            else if (a.name == "material_index" && a.domain == kDomainFace)
                copy_array(file, a.data, faces, out.face_materials, a.single);
            else if (a.name == "sharp_face" && a.domain == kDomainFace) {
                std::vector<std::uint8_t> sharp;
                if (copy_array(file, a.data, faces, sharp, a.single)) {
                    out.face_smooth.resize(faces);
                    for (std::size_t i = 0; i < faces; ++i)
                        out.face_smooth[i] = sharp[i] ? 0 : 1;
                }
            }
        }
        if (uv)
            copy_array(file, uv->data, corners, out.uvs, uv->single);
        const auto edges = static_cast<std::size_t>(std::max(0, mesh.integer("totedge")));
        std::vector<std::array<std::int32_t, 2>> edge_verts;
        std::vector<float> crease;
        std::vector<std::uint8_t> sharp;
        for (const Attribute &a : attributes) {
            if (a.domain != kDomainEdge)
                continue;
            if (a.name == ".edge_verts")
                copy_array(file, a.data, edges, edge_verts, a.single);
            else if (a.name == "crease_edge")
                copy_array(file, a.data, edges, crease, a.single);
            else if (a.name == "sharp_edge")
                copy_array(file, a.data, edges, sharp, a.single);
        }
        add_creases(out, edge_verts, crease);
        add_sharp_edges(out, edge_verts, sharp);
    }
    read_creases(file, mesh, out);

    /* Earlier versions use CustomData layers, with the legacy structs up to
     * Blender 3.6. */
    if (!have_positions) {
        for (const Layer &layer : custom_data_layers(file, mesh, "vdata")) {
            if (layer.type == kCdPropFloat3 && layer.name == "position")
                have_positions = copy_array(file, layer.data, verts, out.positions);
            else if (layer.type == kCdMVert)
                have_positions = copy_struct_field(file, layer.data, verts, "co", out.positions);
            if (have_positions)
                break;
        }
    }
    struct LegacyFace {
        int start = 0, size = 0, material = 0, flag = 0;
    };
    std::vector<LegacyFace> legacy_faces;
    for (const Layer &layer : custom_data_layers(file, mesh, "pdata")) {
        if (layer.type == kCdPropInt32 && layer.name == "material_index" && out.face_materials.empty())
            copy_array(file, layer.data, faces, out.face_materials);
        else if (layer.type == kCdPropBool && layer.name == "sharp_face" && out.face_smooth.empty()) {
            std::vector<std::uint8_t> sharp;
            if (copy_array(file, layer.data, faces, sharp)) {
                out.face_smooth.resize(faces);
                for (std::size_t i = 0; i < faces; ++i)
                    out.face_smooth[i] = sharp[i] ? 0 : 1;
            }
        } else if (layer.type == kCdMPoly && layer.data) {
            const int poly = layer.data->sdna;
            const Struct *s = file.struct_at(poly);
            if (!s || layer.data->length < s->size * faces)
                continue;
            legacy_faces.resize(faces);
            for (std::size_t i = 0; i < faces; ++i) {
                const View p = file.element(*layer.data, poly, i);
                legacy_faces[i] = {p.integer("loopstart"), p.integer("totloop"),
                                   p.integer("mat_nr"), p.integer("flag")};
            }
        }
    }
    std::vector<Layer> uv_layers;
    for (const Layer &layer : custom_data_layers(file, mesh, "ldata")) {
        if (!have_corners && layer.type == kCdPropInt32 && layer.name == ".corner_vert")
            have_corners = copy_array(file, layer.data, corners, out.corner_verts);
        else if (!have_corners && layer.type == kCdMLoop && layer.data) {
            std::vector<std::array<std::int32_t, 1>> v;
            if (copy_struct_field(file, layer.data, corners, "v", v)) {
                out.corner_verts.resize(corners);
                for (std::size_t i = 0; i < corners; ++i)
                    out.corner_verts[i] = v[i][0];
                have_corners = true;
            }
        } else if (layer.type == kCdPropFloat2 || layer.type == kCdMLoopUV) {
            if (layer.name.empty() || layer.name[0] != '.')
                uv_layers.push_back(layer);
        }
    }
    if (out.uvs.empty() && !uv_layers.empty()) {
        const int pick = std::clamp(uv_layers.front().active_render, 0,
                                    static_cast<int>(uv_layers.size()) - 1);
        const Layer &uv = uv_layers[static_cast<std::size_t>(pick)];
        if (uv.type == kCdPropFloat2)
            copy_array(file, uv.data, corners, out.uvs);
        else
            copy_struct_field(file, uv.data, corners, "uv", out.uvs);
    }

    std::vector<std::int32_t> offsets;
    if (copy_array(file, mesh.target("poly_offset_indices"), faces + 1, offsets)) {
        out.face_offsets.assign(offsets.begin(), offsets.end());
        have_offsets = true;
    } else if (!legacy_faces.empty()) {
        out.face_offsets.resize(faces + 1);
        bool ordered = true;
        for (std::size_t i = 0; i < faces; ++i) {
            out.face_offsets[i] = legacy_faces[i].start;
            ordered = ordered && legacy_faces[i].start >= 0 && legacy_faces[i].size >= 0 &&
                      (i + 1 == faces || legacy_faces[i].start + legacy_faces[i].size ==
                                             legacy_faces[i + 1].start);
        }
        out.face_offsets[faces] = legacy_faces.back().start + legacy_faces.back().size;
        have_offsets = ordered;
    }
    if (!legacy_faces.empty()) {
        if (out.face_materials.empty()) {
            out.face_materials.resize(faces);
            for (std::size_t i = 0; i < faces; ++i)
                out.face_materials[i] = legacy_faces[i].material;
        }
        if (out.face_smooth.empty()) {
            out.face_smooth.resize(faces);
            for (std::size_t i = 0; i < faces; ++i)
                out.face_smooth[i] = (legacy_faces[i].flag & kLegacyFaceSmooth) ? 1 : 0;
        }
    }
    if (file.version < 401 && (mesh.integer("flag") & kLegacyAutoSmooth))
        out.smooth_angle = std::clamp(mesh.number("smoothresh", kPi), 0.0, kPi);
    else if (file.version < 401)
        out.sharp_edges.clear(); /* they counted with Auto Smooth only */

    if (!have_positions || !have_corners || !have_offsets) {
        out.error = "A mesh is stored in a way Flux Motion cannot read.";
        return out;
    }
    if (out.face_offsets.front() != 0 || out.face_offsets.back() != corner_count) {
        out.error = "A mesh is damaged.";
        return out;
    }
    for (std::size_t i = 0; i < faces; ++i)
        if (out.face_offsets[i + 1] < out.face_offsets[i]) {
            out.error = "A mesh is damaged.";
            return out;
        }
    for (const int v : out.corner_verts)
        if (v < 0 || v >= vert_count) {
            out.error = "A mesh is damaged.";
            return out;
        }
    return out;
}

/* ---- images ---- */

/* DXT1/3/5 DDS textures, which Qt does not read. Top mip level only. */
QImage decode_dds(const QByteArray &data)
{
    if (data.size() < 128 || !data.startsWith("DDS "))
        return {};
    auto u32 = [&](int at) {
        std::uint32_t v = 0;
        std::memcpy(&v, data.constData() + at, 4);
        return v;
    };
    const int height = static_cast<int>(u32(12)), width = static_cast<int>(u32(16));
    const QByteArray format = data.mid(84, 4);
    const bool dxt1 = format == "DXT1", dxt3 = format == "DXT3", dxt5 = format == "DXT5";
    if ((!dxt1 && !dxt3 && !dxt5) || width <= 0 || height <= 0 || width > 16384 || height > 16384)
        return {};
    const std::size_t block_size = dxt1 ? 8 : 16;
    const std::size_t blocks = static_cast<std::size_t>((width + 3) / 4) *
                               static_cast<std::size_t>((height + 3) / 4);
    if (static_cast<std::size_t>(data.size()) < 128 + blocks * block_size)
        return {};
    QImage image(width, height, QImage::Format_ARGB32);
    if (image.isNull())
        return {};
    const auto *p = reinterpret_cast<const unsigned char *>(data.constData()) + 128;
    for (int by = 0; by < height; by += 4) {
        for (int bx = 0; bx < width; bx += 4, p += block_size) {
            unsigned char alpha[16];
            std::memset(alpha, 255, sizeof(alpha));
            const unsigned char *colour = p;
            if (dxt3) {
                for (int i = 0; i < 16; ++i)
                    alpha[i] = static_cast<unsigned char>(((p[i / 2] >> ((i & 1) * 4)) & 0xF) * 17);
                colour = p + 8;
            } else if (dxt5) {
                int a[8] = {p[0], p[1]};
                for (int i = 1; i < 7; ++i)
                    a[i + 1] = a[0] > a[1] ? ((7 - i) * a[0] + i * a[1]) / 7
                               : i < 5    ? ((5 - i) * a[0] + i * a[1]) / 5
                                          : (i == 5 ? 0 : 255);
                std::uint64_t bits = 0;
                for (int i = 0; i < 6; ++i)
                    bits |= static_cast<std::uint64_t>(p[2 + i]) << (8 * i);
                for (int i = 0; i < 16; ++i)
                    alpha[i] = static_cast<unsigned char>(a[(bits >> (3 * i)) & 7]);
                colour = p + 8;
            }
            const int c0 = colour[0] | (colour[1] << 8), c1 = colour[2] | (colour[3] << 8);
            int rgb[4][4];
            auto expand = [](int c, int *out) {
                out[0] = ((c >> 11) & 31) * 255 / 31;
                out[1] = ((c >> 5) & 63) * 255 / 63;
                out[2] = (c & 31) * 255 / 31;
                out[3] = 255;
            };
            expand(c0, rgb[0]);
            expand(c1, rgb[1]);
            const bool four = !dxt1 || c0 > c1;
            for (int k = 0; k < 3; ++k) {
                rgb[2][k] = four ? (2 * rgb[0][k] + rgb[1][k]) / 3 : (rgb[0][k] + rgb[1][k]) / 2;
                rgb[3][k] = four ? (rgb[0][k] + 2 * rgb[1][k]) / 3 : 0;
            }
            rgb[2][3] = 255;
            rgb[3][3] = four ? 255 : 0;
            for (int i = 0; i < 16; ++i) {
                const int x = bx + i % 4, y = by + i / 4;
                if (x >= width || y >= height)
                    continue;
                const int *c = rgb[(colour[4 + i / 4] >> ((i % 4) * 2)) & 3];
                image.setPixel(x, y, qRgba(c[0], c[1], c[2], dxt1 ? c[3] : alpha[i]));
            }
        }
    }
    return image;
}

QString image_extension(const QByteArray &head, const QString &name)
{
    if (head.startsWith("\x89PNG"))
        return QStringLiteral("png");
    if (head.startsWith("\xFF\xD8"))
        return QStringLiteral("jpg");
    if (head.startsWith("DDS "))
        return QStringLiteral("dds");
    const QString suffix = QFileInfo(name).suffix().toLower();
    return suffix.isEmpty() ? QStringLiteral("png") : suffix;
}

QString map_folder()
{
    const QString folder = QDir::temp().absoluteFilePath(QStringLiteral("flux-motion/blend-maps"));
    QDir().mkpath(folder);
    return folder;
}

/* Writes bytes once under their hash; DDS becomes PNG. */
QString cached_image(const QByteArray &bytes, const QString &name)
{
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(bytes);
    const QString extension = image_extension(bytes.left(8), name);
    const bool dds = extension == QStringLiteral("dds");
    const QString out = QDir(map_folder()).absoluteFilePath(
        QString::fromLatin1(hash.result().toHex().left(24)) + QLatin1Char('.') +
        (dds ? QStringLiteral("png") : extension));
    if (dds) {
        if (!QFileInfo::exists(out)) {
            const QImage image = decode_dds(bytes);
            QSaveFile save(out);
            if (image.isNull() || !save.open(QIODevice::WriteOnly) || !image.save(&save, "PNG") ||
                !save.commit())
                return {};
        }
    } else if (QFileInfo(out).size() != bytes.size()) {
        QSaveFile save(out);
        if (save.open(QIODevice::WriteOnly) && save.write(bytes) == bytes.size())
            save.commit();
    }
    return QFileInfo::exists(out) ? out : QString();
}

/* A cache file for an image made from others. */
QString derived_image(const QStringList &sources, const QString &settings)
{
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(settings.toUtf8());
    for (const QString &path : sources) {
        const QFileInfo info(path);
        hash.addData(QStringLiteral("|%1|%2|%3").arg(path).arg(info.size())
                         .arg(info.lastModified().toMSecsSinceEpoch()).toUtf8());
    }
    return QDir(map_folder()).absoluteFilePath(
        QString::fromLatin1(hash.result().toHex().left(24)) + QStringLiteral(".png"));
}

bool save_png(const QImage &image, const QString &out)
{
    QSaveFile save(out);
    return save.open(QIODevice::WriteOnly) && image.save(&save, "PNG") && save.commit();
}

/* The texture without its alpha channel: Blender ignores that channel unless
 * the material connects it. */
std::string opaque_image(const std::string &path)
{
    if (path.empty())
        return path;
    const QString source = QString::fromStdString(path);
    const QString out = derived_image({source}, QStringLiteral("opaque"));
    if (!QFileInfo::exists(out)) {
        const QImage image(source);
        if (image.isNull() || !image.hasAlphaChannel() ||
            !save_png(image.convertToFormat(QImage::Format_ARGB32)
                          .convertToFormat(QImage::Format_RGB32), out))
            return path;
    }
    return QDir::toNativeSeparators(out).toStdString();
}

/* Light that shows only where a mask lets it through (lit windows): the
 * colour, or the tiled colour image, multiplied by the mask. */
std::string masked_image(const std::string &mask_path, const std::string &colour_path,
                         const QColor &colour, double tile_u, double tile_v, bool invert)
{
    QStringList sources {QString::fromStdString(mask_path)};
    if (!colour_path.empty())
        sources << QString::fromStdString(colour_path);
    const QString out = derived_image(sources, QStringLiteral("mask|%1|%2|%3|%4")
                                          .arg(colour.rgb()).arg(tile_u).arg(tile_v)
                                          .arg(invert ? 1 : 0));
    if (!QFileInfo::exists(out)) {
        QImage mask(sources.front());
        if (mask.isNull())
            return {};
        if (mask.width() > 2048 || mask.height() > 2048)
            mask = mask.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        mask = mask.convertToFormat(QImage::Format_RGB32);
        QImage light;
        if (!colour_path.empty())
            light = QImage(sources.back()).convertToFormat(QImage::Format_RGB32);
        for (int y = 0; y < mask.height(); ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(mask.scanLine(y));
            for (int x = 0; x < mask.width(); ++x) {
                int m = qGray(line[x]);
                if (invert)
                    m = 255 - m;
                QRgb c = colour.rgb();
                if (!light.isNull()) {
                    const double u = tile_u * (x + 0.5) / mask.width();
                    const double v = tile_v * (y + 0.5) / mask.height();
                    c = light.pixel(std::min(light.width() - 1, int((u - std::floor(u)) * light.width())),
                                    std::min(light.height() - 1, int((v - std::floor(v)) * light.height())));
                }
                line[x] = qRgb(qRed(c) * m / 255, qGreen(c) * m / 255, qBlue(c) * m / 255);
            }
        }
        if (!save_png(mask, out))
            return {};
    }
    return QDir::toNativeSeparators(out).toStdString();
}

/* A path stored in the file, found as given, relative ("//") to the scene,
 * or next to the scene. */
QString scene_file(const File &file, QString name)
{
    name.replace('\\', '/');
    if (name.isEmpty())
        return {};
    QStringList candidates;
    if (name.startsWith(QStringLiteral("//")))
        candidates << file.dir.absoluteFilePath(name.mid(2));
    else
        candidates << name;
    const QString base = QFileInfo(name).fileName();
    candidates << file.dir.absoluteFilePath(base)
               << file.dir.absoluteFilePath(QStringLiteral("textures/") + base);
    for (const QString &candidate : candidates) {
        const QFileInfo info(QDir::cleanPath(candidate));
        if (info.isFile())
            return info.absoluteFilePath();
    }
    return {};
}

QByteArray packed_bytes(const File &file, const View &packed)
{
    if (!packed)
        return {};
    const Block *data = packed.target("data");
    const int size = packed.integer("size");
    if (!data || size <= 0 || static_cast<std::size_t>(size) > data->length)
        return {};
    return QByteArray(file.bytes.data() + data->offset, size);
}

/* The file of an image: its packed copy (written out once), or the file it
 * names. */
std::string image_file(const File &file, const Block *image_block)
{
    if (!image_block || image_block->code != kCodeImage)
        return {};
    const View image = file.view(*image_block);
    if (!image)
        return {};
    QString name = QString::fromUtf8(
        image.text(image.has("filepath") ? "filepath" : "name").c_str());
    View packed = image.deref("packedfile");
    if (!packed) {
        /* Blender 2.80+ also lists packed files (per view or tile). */
        for_each_item(file, image.sub("packedfiles"), [&](const View &item, std::uint64_t) {
            if (!packed)
                packed = item.deref("packedfile");
        });
    }
    const QByteArray bytes = packed_bytes(file, packed);
    if (!bytes.isEmpty()) {
        const QString out = cached_image(bytes, name);
        if (!out.isEmpty())
            return QDir::toNativeSeparators(out).toStdString();
    }
    QString found = scene_file(file, name);
    if (found.endsWith(QStringLiteral(".dds"), Qt::CaseInsensitive)) {
        QFile source(found);
        found = source.open(QIODevice::ReadOnly) ? cached_image(source.readAll(), found) : QString();
    }
    if (found.isEmpty() && !name.isEmpty()) {
        const QString shown = QString(name).replace('\\', '/');
        file.missing_images.insert(shown.mid(shown.lastIndexOf('/') + 1).toStdString());
    }
    return found.isEmpty() ? std::string() : QDir::toNativeSeparators(found).toStdString();
}

/* ---- materials ---- */

/* A node's type name. Files from before 2.67 only carry its number. */
std::string node_type(const View &node)
{
    std::string name = node.text("idname");
    if (!name.empty())
        return name;
    static const std::pair<int, const char *> kNumbers[] = {
        {2, "ShaderNodeGroup"}, {6, "NodeReroute"}, {7, "NodeGroupInput"},
        {8, "NodeGroupOutput"}, {101, "ShaderNodeRGB"}, {102, "ShaderNodeValue"},
        {103, "ShaderNodeMixRGB"}, {104, "ShaderNodeValToRGB"}, {119, "ShaderNodeInvert"},
        {122, "ShaderNodeHueSaturation"}, {124, "ShaderNodeOutputMaterial"},
        {128, "ShaderNodeMixShader"}, {130, "ShaderNodeBackground"},
        {131, "ShaderNodeBsdfAnisotropic"}, {132, "ShaderNodeBsdfDiffuse"},
        {133, "ShaderNodeBsdfGlossy"}, {134, "ShaderNodeBsdfGlass"},
        {137, "ShaderNodeBsdfTranslucent"}, {138, "ShaderNodeBsdfTransparent"},
        {139, "ShaderNodeBsdfVelvet"}, {140, "ShaderNodeEmission"},
        {143, "ShaderNodeTexImage"}, {156, "ShaderNodeAddShader"}, {159, "ShaderNodeHoldout"},
        {163, "ShaderNodeGamma"}, {165, "ShaderNodeBrightContrast"},
        {173, "ShaderNodeBsdfRefraction"}, {175, "ShaderNodeNormalMap"},
        {177, "ShaderNodeSubsurfaceScattering"}, {179, "ShaderNodeBsdfToon"},
        {193, "ShaderNodeBsdfPrincipled"}};
    const int number = node.integer("type");
    for (const auto &[value, type] : kNumbers)
        if (value == number)
            return type;
    return name;
}

/* A node tree, with the group node (and its tree) it was entered through. */
struct NodeGraph {
    struct Link {
        std::uint64_t from_node = 0, from_socket = 0, to_node = 0, to_socket = 0;
    };
    std::unordered_map<std::uint64_t, View> nodes;
    std::vector<std::uint64_t> order;
    std::vector<Link> links;
    const NodeGraph *outer = nullptr;
    std::uint64_t group = 0;
};

NodeGraph read_graph(const File &file, const View &tree)
{
    NodeGraph graph;
    for_each_item(file, tree.sub("nodes"), [&](const View &node, std::uint64_t address) {
        graph.nodes.emplace(address, node);
        graph.order.push_back(address);
    });
    for_each_item(file, tree.sub("links"), [&](const View &link, std::uint64_t) {
        graph.links.push_back({link.pointer("fromnode"), link.pointer("fromsock"),
                               link.pointer("tonode"), link.pointer("tosock")});
    });
    return graph;
}

struct Socket {
    std::string identifier, name;
    View view;
    std::uint64_t address = 0;
};

std::vector<Socket> node_sockets(const File &file, const View &node, const char *list)
{
    std::vector<Socket> out;
    for_each_item(file, node.sub(list), [&](const View &socket, std::uint64_t address) {
        std::string identifier = socket.text("identifier");
        const std::string name = socket.text("name");
        out.push_back({identifier.empty() ? name : identifier, name, socket, address});
    });
    return out;
}

bool find_socket(const File &file, const View &node, std::initializer_list<const char *> ids,
                 Socket &out)
{
    const std::vector<Socket> inputs = node_sockets(file, node, "inputs");
    for (const char *id : ids)
        for (const Socket &s : inputs)
            if (s.identifier == id) {
                out = s;
                return true;
            }
    return false;
}

std::array<double, 4> socket_value(const Socket &socket, std::array<double, 4> fallback)
{
    const View v = socket.view.deref("default_value");
    if (!v)
        return fallback;
    if (v.struct_name() == "bNodeSocketValueRGBA")
        return v.floats4("value", fallback);
    if (v.struct_name() == "bNodeSocketValueFloat") {
        const double x = v.number("value", fallback[0]);
        return {x, x, x, 1.0};
    }
    return fallback;
}

/* What feeds a socket, looking through reroutes and node groups. */
struct Source {
    const NodeGraph *graph = nullptr;
    std::uint64_t node = 0, socket = 0;
};

class MaterialReader {
public:
    MaterialReader(const File &file) : file_(file) {}

    /* A colour or value: a constant, an image, or both. */
    struct Input {
        std::array<double, 4> value {0.8, 0.8, 0.8, 1.0};
        std::string map;
        bool direct = false;    /* the image plugs straight in */
        bool resolved = true;   /* false: procedural, the value is a guess */
        double tile_u = 1.0, tile_v = 1.0; /* repeats of the image */
    };

    struct Shader {
        enum class Kind { None, Surface, Glossy, Glass, Emission, Transparent };
        Kind kind = Kind::None;
        std::array<double, 4> colour {0.8, 0.8, 0.8, 1.0};
        std::string colour_map, metallic_map, roughness_map, emission_map, normal_map;
        double metallic = 0.0, roughness = 0.5, alpha = 1.0, ior = 1.5, specular = 0.5;
        double normal_strength = 1.0;
        double tile_u = 1.0, tile_v = 1.0; /* of the emission map */
        std::array<double, 4> emission {0, 0, 0, 1}; /* over 1: a lamp */
        double map_strength = 1.0;                   /* of the emission map */
    };

    bool source_of(const NodeGraph &graph, std::uint64_t node, std::uint64_t socket,
                   Source &out, int depth = 0)
    {
        if (depth > 32)
            return false;
        for (const NodeGraph::Link &link : graph.links) {
            if (link.to_node != node || link.to_socket != socket)
                continue;
            auto it = graph.nodes.find(link.from_node);
            if (it == graph.nodes.end())
                return false;
            const std::string type = node_type(it->second);
            if (type == "NodeReroute") {
                const auto inputs = node_sockets(file_, it->second, "inputs");
                return !inputs.empty() &&
                       source_of(graph, link.from_node, inputs.front().address, out, depth + 1);
            }
            if (type == "NodeGroupInput") {
                /* The same-named input of the group node outside. */
                std::string identifier;
                for (const Socket &s : node_sockets(file_, it->second, "outputs"))
                    if (s.address == link.from_socket)
                        identifier = s.identifier;
                if (!graph.outer)
                    return false;
                const View &group = graph.outer->nodes.at(graph.group);
                for (const Socket &s : node_sockets(file_, group, "inputs"))
                    if (s.identifier == identifier) {
                        if (source_of(*graph.outer, graph.group, s.address, out, depth + 1))
                            return true;
                        out = {graph.outer, graph.group, s.address}; /* its value */
                        return true;
                    }
                return false;
            }
            if (type == "ShaderNodeGroup") {
                const NodeGraph *inner = group_graph(graph, link.from_node);
                if (!inner)
                    return false;
                std::string identifier;
                for (const Socket &s : node_sockets(file_, it->second, "outputs"))
                    if (s.address == link.from_socket)
                        identifier = s.identifier;
                for (const std::uint64_t address : inner->order) {
                    const View &end = inner->nodes.at(address);
                    if (node_type(end) != "NodeGroupOutput")
                        continue;
                    for (const Socket &s : node_sockets(file_, end, "inputs"))
                        if (s.identifier == identifier)
                            return source_of(*inner, address, s.address, out, depth + 1);
                }
                return false;
            }
            out = {&graph, link.from_node, link.from_socket};
            return true;
        }
        return false;
    }

    Input input(const NodeGraph &graph, std::uint64_t node, const Socket &socket,
                std::array<double, 4> fallback, int depth = 0)
    {
        Input out;
        out.value = socket_value(socket, fallback);
        Source from;
        if (depth > 24 || !source_of(graph, node, socket.address, from))
            return out;
        const View &n = from.graph->nodes.at(from.node);
        const std::string type = node_type(n);
        auto follow = [&](std::initializer_list<const char *> ids) {
            Socket s;
            if (!find_socket(file_, n, ids, s))
                return out;
            Input in = input(*from.graph, from.node, s, out.value, depth + 1);
            in.direct = false;
            return in;
        };
        if (type == "ShaderNodeGroup" || type == "NodeGroupInput") {
            /* A group input left unconnected outside. */
            for (const Socket &s : node_sockets(file_, n, "inputs"))
                if (s.address == from.socket)
                    out.value = socket_value(s, out.value);
            return out;
        }
        if (type == "ShaderNodeTexImage" || type == "ShaderNodeTexEnvironment") {
            out.map = image_file(file_, n.target("id"));
            out.direct = true;
            out.value = {1, 1, 1, 1};
            out.resolved = !out.map.empty();
            const View mapping = n.deref("storage").sub("base").sub("tex_mapping");
            out.tile_u = std::abs(mapping.number("size", 1.0, 0));
            out.tile_v = std::abs(mapping.number("size", 1.0, 1));
            if (out.map.empty())
                out.value = fallback;
            return out;
        }
        if (type == "ShaderNodeRGB" || type == "ShaderNodeValue") {
            for (const Socket &s : node_sockets(file_, n, "outputs"))
                out.value = socket_value(s, out.value);
            return out;
        }
        if (type == "ShaderNodeValToRGB") {
            /* A ramp: the mean of its stops stands for it. */
            const View band = n.deref("storage");
            const int stops = std::clamp(band.integer("tot"), 0, 32);
            std::array<double, 4> sum {};
            for (int i = 0; i < stops; ++i) {
                const View stop = band.element_of("data", i);
                const char *channel[4] = {"r", "g", "b", "a"};
                for (int c = 0; c < 4; ++c)
                    sum[static_cast<std::size_t>(c)] += stop.number(channel[c]) / stops;
            }
            if (stops > 0)
                out.value = sum;
            return out;
        }
        if (type == "ShaderNodeHueSaturation" || type == "ShaderNodeGamma" ||
            type == "ShaderNodeBrightContrast" || type == "ShaderNodeInvert" ||
            type == "ShaderNodeRGBCurve")
            return follow({"Color"});
        if (type == "ShaderNodeMix" || type == "ShaderNodeMixRGB") {
            Socket a, b, factor;
            if (find_socket(file_, n, {"A_Color", "Color1"}, a) &&
                find_socket(file_, n, {"B_Color", "Color2"}, b)) {
                const Input left = input(*from.graph, from.node, a, out.value, depth + 1);
                const Input right = input(*from.graph, from.node, b, out.value, depth + 1);
                const double t = find_socket(file_, n, {"Factor_Float", "Fac"}, factor)
                    ? std::clamp(socket_value(factor, {0.5, 0, 0, 0})[0], 0.0, 1.0) : 0.5;
                Input mixed = !left.map.empty() ? left : right;
                if (left.map.empty() && right.map.empty())
                    for (std::size_t i = 0; i < 4; ++i)
                        mixed.value[i] = left.value[i] + (right.value[i] - left.value[i]) * t;
                mixed.direct = false;
                return mixed;
            }
        }
        out.resolved = false;
        return out;
    }

    Shader shader(const NodeGraph &graph, std::uint64_t node, std::uint64_t socket, int depth = 0)
    {
        Shader out;
        Source from;
        if (depth > 24 || !source_of(graph, node, socket, from))
            return out;
        const NodeGraph &g = *from.graph;
        const View &n = g.nodes.at(from.node);
        const std::string type = node_type(n);
        auto read = [&](std::initializer_list<const char *> ids, std::array<double, 4> fallback,
                        Input &result) {
            Socket s;
            result.value = fallback;
            if (!find_socket(file_, n, ids, s))
                return false;
            result = input(g, from.node, s, fallback);
            return true;
        };
        auto number = [&](std::initializer_list<const char *> ids, double fallback) {
            Input in;
            read(ids, {fallback, fallback, fallback, 1}, in);
            return in.value[0];
        };
        auto colour = [&](std::initializer_list<const char *> ids) {
            Input in;
            read(ids, {0.8, 0.8, 0.8, 1.0}, in);
            out.colour = in.value;
            out.colour_map = in.map;
        };
        auto roughness = [&](std::initializer_list<const char *> ids, double fallback) {
            Input in;
            read(ids, {fallback, fallback, fallback, 1}, in);
            if (in.direct)
                out.roughness_map = in.map;
            /* A map holds the values themselves; the number scales it. */
            out.roughness = !out.roughness_map.empty() ? 1.0
                : in.map.empty() && in.resolved ? in.value[0] : fallback;
        };
        auto normal = [&]() {
            Socket s;
            Source map;
            if (!find_socket(file_, n, {"Normal"}, s) || !source_of(g, from.node, s.address, map))
                return;
            const View &m = map.graph->nodes.at(map.node);
            if (node_type(m) != "ShaderNodeNormalMap")
                return;
            Socket c, strength;
            if (find_socket(file_, m, {"Color"}, c)) {
                const Input image = input(*map.graph, map.node, c, {0.5, 0.5, 1, 1});
                out.normal_map = image.map;
            }
            if (find_socket(file_, m, {"Strength"}, strength))
                out.normal_strength = std::clamp(socket_value(strength, {1, 0, 0, 0})[0], 0.0, 4.0);
        };

        using Kind = Shader::Kind;
        if (type == "ShaderNodeBsdfPrincipled") {
            out.kind = Kind::Surface;
            colour({"Base Color"});
            Input metallic;
            read({"Metallic"}, {0, 0, 0, 1}, metallic);
            if (metallic.direct)
                out.metallic_map = metallic.map;
            out.metallic = !out.metallic_map.empty() ? 1.0
                : metallic.map.empty() && metallic.resolved ? metallic.value[0] : 0.0;
            roughness({"Roughness"}, 0.5);
            out.specular = number({"Specular IOR Level", "Specular"}, 0.5);
            out.ior = number({"IOR"}, 1.5);
            Input alpha;
            read({"Alpha"}, {1, 1, 1, 1}, alpha);
            out.alpha = alpha.map.empty() && alpha.resolved ? alpha.value[0] : 1.0;
            Input emission;
            Socket s;
            const double strength = std::max(0.0, number({"Emission Strength"}, 1.0));
            if (strength > 0.0 && find_socket(file_, n, {"Emission Color", "Emission"}, s)) {
                emission = input(g, from.node, s, {0, 0, 0, 1});
                for (std::size_t i = 0; i < 3; ++i)
                    out.emission[i] = emission.map.empty()
                        ? emission.value[i] * strength : 0.0;
                out.emission_map = emission.map;
                out.map_strength = strength;
            }
            normal();
        } else if (type == "ShaderNodeBsdfDiffuse" || type == "ShaderNodeBsdfTranslucent" ||
                   type == "ShaderNodeSubsurfaceScattering" || type == "ShaderNodeBsdfToon" ||
                   type == "ShaderNodeBsdfSheen" || type == "ShaderNodeBsdfVelvet") {
            out.kind = Kind::Surface;
            colour({"Color"});
            out.roughness = 0.9;
            out.specular = 0.2;
            normal();
        } else if (type == "ShaderNodeBsdfAnisotropic" || type == "ShaderNodeBsdfGlossy" ||
                   type == "ShaderNodeBsdfMetallic") {
            out.kind = Kind::Glossy;
            colour({"Color", "Base Color"});
            roughness({"Roughness"}, 0.2);
            out.metallic = 1.0;
            normal();
        } else if (type == "ShaderNodeBsdfGlass" || type == "ShaderNodeBsdfRefraction") {
            out.kind = Kind::Glass;
            colour({"Color"});
            roughness({"Roughness"}, 0.05);
            out.ior = number({"IOR"}, 1.45);
            out.alpha = 0.35;
        } else if (type == "ShaderNodeEmission" || type == "ShaderNodeBackground") {
            out.kind = Kind::Emission;
            Input in;
            read({"Color"}, {0.8, 0.8, 0.8, 1}, in);
            const double strength = std::max(0.0, number({"Strength"}, 1.0));
            out.colour = {0, 0, 0, 1};
            out.emission_map = in.map;
            out.map_strength = strength;
            out.tile_u = in.tile_u;
            out.tile_v = in.tile_v;
            for (std::size_t i = 0; i < 3; ++i)
                out.emission[i] = in.map.empty() ? in.value[i] * strength : 0.0;
        } else if (type == "ShaderNodeBsdfTransparent" || type == "ShaderNodeHoldout") {
            out.kind = Kind::Transparent;
            out.alpha = 0.0;
        } else if (type == "ShaderNodeMixShader" || type == "ShaderNodeAddShader") {
            const bool add = type == "ShaderNodeAddShader";
            std::vector<Socket> sides;
            double factor = 0.5;
            bool constant = false;
            std::string mask;
            for (const Socket &s : node_sockets(file_, n, "inputs")) {
                if (s.name == "Shader") {
                    sides.push_back(s);
                } else if (!add) {
                    Source linked;
                    constant = !source_of(g, from.node, s.address, linked);
                    if (constant)
                        factor = std::clamp(socket_value(s, {0.5, 0, 0, 0})[0], 0.0, 1.0);
                    else
                        mask = input(g, from.node, s, {0.5, 0.5, 0.5, 1}).map;
                }
            }
            if (sides.size() < 2)
                return out;
            const Shader a = shader(g, from.node, sides[0].address, depth + 1);
            const Shader b = shader(g, from.node, sides[1].address, depth + 1);
            return combine(a, b, factor, constant || add, add, mask);
        }
        return out;
    }

    /* Two shaders as one material. */
    static Shader combine(const Shader &a, const Shader &b, double factor, bool known, bool add,
                          const std::string &mask)
    {
        using Kind = Shader::Kind;
        if (a.kind == Kind::None)
            return b;
        if (b.kind == Kind::None)
            return a;
        if (a.kind == Kind::Transparent || b.kind == Kind::Transparent) {
            const bool first = a.kind == Kind::Transparent;
            Shader out = first ? b : a;
            /* A textured factor cuts shapes out; a number fades. */
            if (known && !add)
                out.alpha *= first ? factor : 1.0 - factor;
            return out;
        }
        if (a.kind == Kind::Emission || b.kind == Kind::Emission) {
            const bool first = a.kind == Kind::Emission;
            const Shader &light = first ? a : b;
            Shader out = first ? b : a;
            if (!known && !mask.empty()) {
                const double peak = std::max({1.0, light.emission[0], light.emission[1],
                                              light.emission[2]});
                const std::string baked = masked_image(
                    mask, light.emission_map,
                    QColor::fromRgb(srgb_colour({light.emission[0] / peak, light.emission[1] / peak,
                                                 light.emission[2] / peak, 1.0})),
                    light.tile_u, light.tile_v, first);
                if (!baked.empty()) {
                    out.emission_map = baked;
                    out.map_strength = light.emission_map.empty() ? peak : light.map_strength;
                    out.emission = {0, 0, 0, 1};
                    return out;
                }
            }
            const double weight = add ? 1.0 : first ? 1.0 - factor : factor;
            for (std::size_t i = 0; i < 3; ++i)
                out.emission[i] += light.emission[i] * weight;
            if (!light.emission_map.empty()) {
                out.emission_map = light.emission_map;
                out.map_strength = light.map_strength * weight;
            }
            return out;
        }
        /* A coat of gloss over a matte surface. */
        const bool a_matte = a.kind == Kind::Surface, b_matte = b.kind == Kind::Surface;
        if (a_matte != b_matte && (a.kind == Kind::Glossy || b.kind == Kind::Glossy)) {
            Shader out = a_matte ? a : b;
            const Shader &gloss = a_matte ? b : a;
            const double weight = add ? 0.5 : a_matte ? factor : 1.0 - factor;
            out.roughness = out.roughness + (gloss.roughness - out.roughness) *
                                                std::clamp(weight * 2.0, 0.0, 1.0);
            out.specular = 0.5;
            if (out.roughness_map.empty() && !gloss.roughness_map.empty()) {
                out.roughness_map = gloss.roughness_map;
                out.roughness = 1.0;
            }
            if (out.normal_map.empty())
                out.normal_map = gloss.normal_map;
            return out;
        }
        Shader out = factor > 0.5 ? b : a;
        const Shader &other = factor > 0.5 ? a : b;
        if (out.colour_map.empty() && !other.colour_map.empty()) {
            out.colour_map = other.colour_map;
            out.colour = other.colour;
        }
        return out;
    }

private:
    const NodeGraph *group_graph(const NodeGraph &outer, std::uint64_t group)
    {
        for (const auto &known : groups_)
            if (known->outer == &outer && known->group == group)
                return known.get();
        int levels = 0;
        for (const NodeGraph *g = &outer; g->outer; g = g->outer)
            if (++levels > 8)
                return nullptr;
        const Block *tree = outer.nodes.at(group).target("id");
        if (!tree)
            return nullptr;
        auto graph = std::make_unique<NodeGraph>(read_graph(file_, file_.view(*tree)));
        graph->outer = &outer;
        graph->group = group;
        groups_.push_back(std::move(graph));
        return groups_.back().get();
    }

    const File &file_;
    std::vector<std::unique_ptr<NodeGraph>> groups_;
};

/* The images whose alpha channel the node tree (or a group in it) uses. */
void collect_alpha_images(const File &file, const View &tree, std::set<std::string> &out, int depth)
{
    const NodeGraph graph = read_graph(file, tree);
    for (const std::uint64_t address : graph.order) {
        const View &node = graph.nodes.at(address);
        const std::string type = node_type(node);
        if (type == "ShaderNodeGroup" && depth < 8) {
            if (const Block *group = node.target("id"))
                collect_alpha_images(file, file.view(*group), out, depth + 1);
            continue;
        }
        if (type != "ShaderNodeTexImage")
            continue;
        for (const Socket &s : node_sockets(file, node, "outputs"))
            for (const NodeGraph::Link &link : graph.links)
                if (s.identifier == "Alpha" && link.from_socket == s.address)
                    out.insert(image_file(file, node.target("id")));
    }
}

ModelMaterial read_material(const File &file, const Block &block)
{
    ModelMaterial m;
    const View material = file.view(block);
    if (!material)
        return m;
    m.has_material = true;
    m.srgb_colors = true;
    m.material_name = material.id_name();
    /* Without nodes: the viewport display values. */
    m.has_diffuse_color = true;
    m.diffuse_color = srgb_colour({material.number("r", 0.8), material.number("g", 0.8),
                                   material.number("b", 0.8), 1.0});
    m.has_metallic = true;
    m.metallic = std::clamp(material.number("metallic"), 0.0, 1.0);
    m.has_roughness = true;
    m.roughness = std::clamp(material.number("roughness", 0.4), 0.02, 1.0);
    const double viewport_alpha = material.number(material.has("a") ? "a" : "alpha", 1.0);
    if (viewport_alpha < 0.999) {
        m.has_alpha = true;
        m.alpha = std::clamp(viewport_alpha, 0.0, 1.0);
    }

    const View tree = material.deref("nodetree");
    const bool nodes_on = file.version >= 500 || material.integer("use_nodes") != 0;
    if (!tree || !nodes_on) {
        /* Blender Internal materials: the first image texture. */
        const Field *mtex = material.field("mtex");
        for (int i = 0; mtex && i < mtex->count && m.diffuse_map.empty(); ++i) {
            const View texture = material.deref("mtex", i).deref("tex");
            if (texture)
                m.diffuse_map = image_file(file, texture.target("ima"));
        }
        if (!(material.integer("mode") & (1 << 16))) /* MA_TRANSP */
            m.diffuse_map = opaque_image(m.diffuse_map);
        return m;
    }
    const NodeGraph graph = read_graph(file, tree);
    MaterialReader reader(file);

    /* The surface of the active Material Output, else any output. */
    MaterialReader::Shader shader;
    bool found = false;
    for (const std::uint64_t address : graph.order) {
        const View &node = graph.nodes.at(address);
        if (node_type(node) != "ShaderNodeOutputMaterial")
            continue;
        Socket surface;
        if (!find_socket(file, node, {"Surface"}, surface))
            continue;
        const MaterialReader::Shader candidate = reader.shader(graph, address, surface.address);
        const bool active = (node.integer("flag") & (1 << 6)) != 0; /* NODE_DO_OUTPUT */
        if (candidate.kind != MaterialReader::Shader::Kind::None && (!found || active)) {
            shader = candidate;
            found = true;
        }
    }
    if (!found)
        return m;

    m.diffuse_color = srgb_colour(shader.colour);
    m.diffuse_map = shader.colour_map;
    std::set<std::string> alpha_images;
    collect_alpha_images(file, tree, alpha_images, 0);
    if (!alpha_images.count(m.diffuse_map))
        m.diffuse_map = opaque_image(m.diffuse_map);
    m.metallic = std::clamp(shader.metallic, 0.0, 1.0);
    m.metallic_map = shader.metallic_map;
    m.roughness = std::clamp(shader.roughness, 0.02, 1.0);
    m.roughness_map = shader.roughness_map;
    m.has_specular = true;
    m.specular = std::clamp(shader.specular, 0.0, 1.0);
    if (shader.ior > 1.0001) {
        m.has_ior = true;
        m.ior = std::clamp(shader.ior, 1.0, 4.0);
    }
    m.has_alpha = shader.alpha < 0.999;
    m.alpha = std::clamp(shader.alpha, 0.0, 1.0);
    m.emission_map = shader.emission_map;
    const double peak = std::max({shader.emission[0], shader.emission[1], shader.emission[2]});
    if (shader.emission[0] + shader.emission[1] + shader.emission[2] > 1.0e-4) {
        /* Lamps are brighter than 1: the colour keeps its hue and the rest
         * is its strength. */
        const double strength = std::max(1.0, peak);
        m.has_emission = true;
        m.emission_strength = std::min(strength, 1000.0);
        m.emission_color = srgb_colour({shader.emission[0] / strength, shader.emission[1] / strength,
                                        shader.emission[2] / strength, 1.0});
    } else if (!m.emission_map.empty()) {
        m.emission_strength = std::clamp(shader.map_strength, 0.0, 1000.0);
    }
    m.normal_map = shader.normal_map;
    m.normal_strength = shader.normal_strength;
    return m;
}

/* ---- modifiers ---- */

std::string modifier_label(std::string name)
{
    const std::size_t end = name.find("ModifierData");
    if (end != std::string::npos)
        name.resize(end);
    return name == "Nodes" ? std::string("Geometry Nodes") : name;
}

/* The object's modifiers that take part in renders, in stack order. */
template <typename Fn>
void for_each_modifier(const File &file, const View &object, Fn &&fn)
{
    for_each_item(file, object.sub("modifiers"), [&](const View &item, std::uint64_t) {
        const View base = item.sub("modifier");
        if (base && (base.integer("mode") & kModifierRender))
            fn(item, item.struct_name());
    });
}

bool supported_modifier(const std::string &type)
{
    return type == "MirrorModifierData" || type == "ArrayModifierData" ||
           type == "SolidifyModifierData" || type == "SubsurfModifierData";
}

/* Blender 4.1 and later: Shade Auto Smooth is a node modifier. */
bool is_smooth_by_angle(const View &modifier)
{
    const std::string name = modifier.deref("node_group").id_name();
    return name.compare(0, 15, "Smooth by Angle") == 0;
}

/* The value given to an input of a node modifier. */
double modifier_input(const File &file, const View &modifier, const char *identifier, double fallback)
{
    const View properties = modifier.sub("settings").deref("properties");
    for_each_item(file, properties.sub("data").sub("group"), [&](const View &item, std::uint64_t) {
        if (item.text("name") != identifier)
            return;
        const int type = item.integer("type"); /* IDP_INT, IDP_FLOAT, IDP_DOUBLE, IDP_BOOLEAN */
        const std::int32_t low = item.sub("data").integer("val");
        const std::int32_t high = item.sub("data").integer("val2");
        if (type == 2) {
            float value = 0.0f;
            std::memcpy(&value, &low, sizeof(value));
            fallback = value;
        } else if (type == 8) {
            const std::int32_t halves[2] = {low, high};
            double value = 0.0;
            std::memcpy(&value, halves, sizeof(value));
            fallback = value;
        } else if (type == 1) {
            fallback = low;
        } else if (type == 10) {
            fallback = low & 0xFF;
        }
    });
    return std::isfinite(fallback) ? fallback : 0.0;
}

std::string skipped_modifiers(const File &file, const View &object)
{
    std::set<std::string> names;
    for_each_modifier(file, object, [&](const View &m, const std::string &type) {
        if (!supported_modifier(type) && !(type == "NodesModifierData" && is_smooth_by_angle(m)))
            names.insert(modifier_label(type));
    });
    std::string out;
    for (const std::string &name : names)
        out += (out.empty() ? "" : ", ") + name;
    return out;
}

M4 world_of(const File &file, const View &modifier, const char *name, bool &found)
{
    const Block *block = modifier.target(name);
    found = block && block->code == kCodeObject;
    return found ? world_matrix(file, file.view(*block)) : M4 {};
}

void apply_modifiers(const File &file, const View &object, RawMesh &mesh,
                     std::size_t max_triangles)
{
    const M4 world = world_matrix(file, object);
    for_each_modifier(file, object, [&](const View &m, const std::string &type) {
        if (type == "MirrorModifierData") {
            MirrorSettings s;
            const int flag = m.integer("flag");
            for (int i = 0; i < 3; ++i)
                s.axis[i] = (flag & (1 << (3 + i))) != 0;
            s.merge = (flag & (1 << 7)) == 0;
            s.mirror_u = (flag & (1 << 1)) != 0;
            s.mirror_v = (flag & (1 << 2)) != 0;
            s.tolerance = m.number("tolerance", 0.001);
            for (int i = 0; i < 2; ++i) {
                s.uv_offset[i] = m.number("uv_offset", 0.0, i);
                s.uv_offset_copy[i] = m.number("uv_offset_copy", 0.0, i);
            }
            bool has_object = false;
            const M4 mirror = world_of(file, m, "mirror_ob", has_object);
            if (has_object)
                s.to_mirror_space = multiply(inverted(mirror), world);
            apply_mirror(mesh, s, max_triangles);
        } else if (type == "ArrayModifierData") {
            ArraySettings s;
            s.count = m.integer("count", 2);
            s.fit_length = m.integer("fit_type") == 1;
            s.length = m.number("length");
            const int offset = m.integer("offset_type");
            s.use_constant = (offset & 1) != 0;
            s.use_relative = (offset & 2) != 0;
            for (int i = 0; i < 3; ++i) {
                s.constant[i] = m.number("offset", 0.0, i);
                s.relative[i] = m.number("scale", 0.0, i);
            }
            bool has_object = false;
            const M4 target = world_of(file, m, "offset_ob", has_object);
            s.use_object = (offset & 4) != 0 && has_object;
            if (s.use_object)
                s.object_offset = multiply(inverted(world), target);
            const int flags = m.integer("flags");
            s.merge = (flags & 1) != 0;
            s.merge_ends = (flags & 2) != 0;
            s.merge_distance = m.number("merge_dist", 0.01);
            apply_array(mesh, s, max_triangles);
        } else if (type == "SolidifyModifierData") {
            if (m.integer("mode") != 0)
                return; /* Complex mode is not applied */
            SolidifySettings s;
            const int flag = m.integer("flag");
            s.thickness = m.number("offset", 0.01);
            s.offset_factor = m.number("offset_fac", -1.0);
            s.rim = (flag & (1 << 0)) != 0;
            s.even = (flag & (1 << 1)) != 0;
            s.flip = (flag & (1 << 5)) != 0;
            s.shell = !(s.rim && (flag & (1 << 6)));
            s.material_offset = m.integer("mat_ofs");
            s.rim_material_offset = m.integer("mat_ofs_rim");
            apply_solidify(mesh, s, max_triangles);
        } else if (type == "SubsurfModifierData") {
            SubdivisionSettings s;
            s.levels = m.integer("renderLevels", 2);
            s.simple = m.integer("subdivType") == 1;
            s.keep_corners = m.integer("boundary_smooth", 0) == 1;
            s.smooth_uvs = m.integer("uv_smooth", 1) != 0;
            apply_subdivision(mesh, s, max_triangles);
        } else if (type == "NodesModifierData" && is_smooth_by_angle(m)) {
            apply_smooth_by_angle(mesh, modifier_input(file, m, "Input_1", kPi / 6.0),
                                  modifier_input(file, m, "Socket_1", 0.0) != 0.0);
        }
    });
}

/* ---- text ---- */

RawMesh read_text(const File &file, const View &object, const View &curve)
{
    TextSettings s;
    s.text = QString::fromUtf8(file.block_text(curve.target("str")).c_str());
    const Block *font_block = curve.target("vfont");
    if (font_block) {
        const View font = file.view(*font_block);
        s.font_data = packed_bytes(file, font.deref("packedfile"));
        const QString name = QString::fromUtf8(
            font.text(font.has("filepath") ? "filepath" : "name").c_str());
        if (name != QStringLiteral("<builtin>"))
            s.font_path = scene_file(file, name).isEmpty() ? name : scene_file(file, name);
    }
    s.size = curve.number("fsize", 1.0);
    s.extrude = std::abs(curve.number(curve.has("extrude") ? "extrude" : "ext1"));
    s.align_x = curve.integer("spacemode");
    s.align_y = curve.integer("align_y");
    s.line_distance = curve.number("linedist", 1.0);
    s.spacing = curve.number("spacing", 1.0);
    s.resolution = curve.integer(curve.integer("resolu_ren") > 0 ? "resolu_ren" : "resolu", 12);
    RawMesh mesh = text_mesh(s);
    /* Text takes the object's first material. */
    (void)object;
    return mesh;
}

/* ---- scene ---- */

struct SceneEntry {
    const Block *object = nullptr;
    bool hidden = false;
};

const Block *current_scene(const File &file)
{
    for (const Block &block : file.blocks) {
        if (block.code == kCodeGlobal) {
            const Block *current = file.view(block).target("curscene");
            if (current && current->code == kCodeScene)
                return current;
        }
    }
    for (const Block &block : file.blocks)
        if (block.code == kCodeScene)
            return &block;
    return nullptr;
}

/* Objects of the scene, in order, each once. Hidden is set for objects,
 * collections or (before 2.80) layers left out of renders. */
std::vector<SceneEntry> scene_objects(const File &file)
{
    std::vector<SceneEntry> out;
    std::unordered_set<const Block *> added;
    const Block *scene = current_scene(file);
    const View scene_view = scene ? file.view(*scene) : View();
    auto add = [&](const Block *object, bool hidden) {
        if (!object || object->code != kCodeObject || !added.insert(object).second)
            return;
        const View ob = file.view(*object);
        out.push_back({object, hidden || (ob.integer("restrictflag") & kObjectHideRender) != 0});
    };
    const View master = scene_view.deref("master_collection");
    if (master) {
        std::unordered_set<std::size_t> visited;
        std::function<void(const View &, bool, int)> walk =
            [&](const View &collection, bool hidden, int depth) {
                if (depth > 64 || !visited.insert(collection.at()).second)
                    return;
                for_each_item(file, collection.sub("gobject"), [&](const View &item, std::uint64_t) {
                    add(item.target("ob"), hidden);
                });
                for_each_item(file, collection.sub("children"), [&](const View &item, std::uint64_t) {
                    const View child = item.deref("collection");
                    if (child)
                        walk(child, hidden || (child.integer("flag") & kCollectionHideRender) != 0,
                             depth + 1);
                });
            };
        walk(master, false, 0);
    } else if (scene_view.has("base")) {
        const unsigned layers = static_cast<unsigned>(scene_view.integer("lay", -1));
        for_each_item(file, scene_view.sub("base"), [&](const View &base, std::uint64_t) {
            add(base.target("object"),
                (static_cast<unsigned>(base.integer("lay", -1)) & layers) == 0);
        });
    }
    if (out.empty()) {
        for (const Block &block : file.blocks)
            if (block.code == kCodeObject)
                add(&block, false);
    }
    return out;
}

/* The mesh or text data of an object that can be shown. */
const Block *object_geometry(const File &file, const Block *object_block)
{
    const View ob = file.view(*object_block);
    if (!ob)
        return nullptr;
    const int type = ob.integer("type");
    const Block *data = ob.target("data");
    if (type == kObjectMesh)
        return data && data->code == kCodeMesh ? data : nullptr;
    if (type == kObjectFont)
        return data && data->code == kCodeCurve ? data : nullptr;
    return nullptr;
}

/* ---- lights and cameras ---- */

std::array<double, 3> normalised(std::array<double, 3> v, std::array<double, 3> fallback)
{
    const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (length < 1.0e-12)
        return fallback;
    return {v[0] / length, v[1] / length, v[2] / length};
}

/* Where an object is and, for lights and cameras, which way it looks (its
 * -Z) and which way is up. A Track To or Damped Track constraint aims it. */
struct Aim {
    std::array<double, 3> position {}, forward {}, up {};
};

Aim object_aim(const File &file, const View &object)
{
    const M4 world = world_matrix(file, object);
    std::array<double, 3> position {world.m[0][3], world.m[1][3], world.m[2][3]};
    std::array<double, 3> forward = normalised({-world.m[0][2], -world.m[1][2], -world.m[2][2]}, {0, 0, -1});
    std::array<double, 3> up = normalised({world.m[0][1], world.m[1][1], world.m[2][1]}, {0, 1, 0});
    for_each_item(file, object.sub("constraints"), [&](const View &constraint, std::uint64_t) {
        if ((constraint.integer("flag") & kConstraintOff) || constraint.number("enforce", 1.0) <= 0.0)
            return;
        const View data = constraint.deref("data");
        const std::string type = data.struct_name();
        if (type != "bTrackToConstraint" && type != "bDampTrackConstraint")
            return;
        const Block *target = data.target("tar");
        if (!target || target->code != kCodeObject)
            return;
        const M4 at = world_matrix(file, file.view(*target));
        forward = normalised({at.m[0][3] - position[0], at.m[1][3] - position[1],
                              at.m[2][3] - position[2]}, forward);
        if (type == "bTrackToConstraint") {
            /* Upright: the world's Z, as near as the direction allows. */
            const double along = forward[2];
            up = normalised({-forward[0] * along, -forward[1] * along, 1.0 - forward[2] * along}, up);
        }
    });
    return {to_title(position), to_title(forward), to_title(up)};
}

void read_lights_and_cameras(const File &file, SceneListing &listing)
{
    const Block *scene = current_scene(file);
    const View scene_view = scene ? file.view(*scene) : View();
    const View render = scene_view.sub("r");
    if (render.integer("xsch") > 0 && render.integer("ysch") > 0) {
        listing.render_width = render.integer("xsch");
        listing.render_height = render.integer("ysch");
    }
    const Block *active = scene_view.target("camera");
    for (const SceneEntry &entry : scene_objects(file)) {
        const View object = file.view(*entry.object);
        const int type = object.integer("type");
        if (type != kObjectLight && type != kObjectCamera)
            continue;
        const Block *data_block = object.target("data");
        if (!data_block)
            continue;
        const View data = file.view(*data_block);
        const Aim aim = object_aim(file, object);
        if (type == kObjectLight) {
            SceneLight light;
            light.name = object.id_name();
            const int kind = data.integer("type");
            light.kind = kind == 1 ? SceneLight::Kind::Sun : kind == 2 ? SceneLight::Kind::Spot
                         : kind == 4 ? SceneLight::Kind::Area : SceneLight::Kind::Point;
            std::array<double, 4> colour {data.number("r", 1.0), data.number("g", 1.0),
                                          data.number("b", 1.0), 1.0};
            light.energy = data.number("energy", 10.0);
            /* Cycles lights of 2.7x kept their strength in nodes. */
            const View tree = data.deref("nodetree");
            if (file.version < 280 && tree && data.integer("use_nodes")) {
                for_each_item(file, tree.sub("nodes"), [&](const View &node, std::uint64_t) {
                    if (node_type(node) != "ShaderNodeEmission")
                        return;
                    Socket s;
                    if (find_socket(file, node, {"Strength"}, s))
                        light.energy = socket_value(s, {light.energy, 0, 0, 0})[0];
                    if (find_socket(file, node, {"Color"}, s))
                        colour = socket_value(s, colour);
                });
            }
            light.color = srgb_colour(colour);
            light.position = aim.position;
            light.direction = aim.forward;
            light.spot_angle = data.number("spotsize", kPi / 4) * 180.0 / kPi;
            light.spot_blend = data.number("spotblend", 0.15);
            light.radius = data.number("radius", data.number("area_size", 0.0));
            light.hidden_in_render = entry.hidden;
            listing.lights.push_back(light);
        } else {
            SceneCamera camera;
            camera.name = object.id_name();
            camera.orthographic = data.integer("type") == 1;
            camera.position = aim.position;
            camera.forward = aim.forward;
            camera.up = aim.up;
            camera.lens = data.number("lens", 50.0);
            camera.sensor_width = data.number("sensor_x", 36.0);
            camera.sensor_height = data.number("sensor_y", 24.0);
            camera.sensor_fit = data.integer("sensor_fit");
            camera.ortho_scale = data.number("ortho_scale", 6.0);
            camera.shift_x = data.number(data.has("shiftx") ? "shiftx" : "shift_x");
            camera.shift_y = data.number(data.has("shifty") ? "shifty" : "shift_y");
            camera.clip_start = data.number(data.has("clipsta") ? "clipsta" : "clip_start", 0.1);
            camera.clip_end = data.number(data.has("clipend") ? "clipend" : "clip_end", 1000.0);
            camera.active = entry.object == active;
            camera.hidden_in_render = entry.hidden;
            listing.cameras.push_back(camera);
        }
    }
}

/* Material blocks of the object's slot_materials: the object's own link where the
 * slot is set to Object, else the mesh's. */
std::vector<const Block *> material_slots(const File &file, const View &object, const View &mesh)
{
    const int object_count = std::max(0, object.integer("totcol"));
    const int mesh_count = std::max(0, mesh.integer("totcol"));
    const int count = std::min(256, std::max(object_count, mesh_count));
    const Block *object_mats = object.target("mat");
    const Block *mesh_mats = mesh.target("mat");
    const Block *bits = object.target("matbits");
    std::vector<const Block *> out(static_cast<std::size_t>(count), nullptr);
    auto entry = [&](const Block *array, int scope, int index, int available) -> const Block * {
        if (!array || index >= available ||
            array->length < file.pointer_size * static_cast<std::size_t>(index + 1))
            return nullptr;
        const Block *m = file.find(
            file.pointer_at(array->offset + file.pointer_size * static_cast<std::size_t>(index)), scope);
        return m && m->code == kCodeMaterial ? m : nullptr;
    };
    for (int i = 0; i < count; ++i) {
        const bool from_object = bits && static_cast<std::size_t>(i) < bits->length &&
                                 file.bytes[bits->offset + static_cast<std::size_t>(i)] != 0;
        out[static_cast<std::size_t>(i)] = from_object
            ? entry(object_mats, object.scope(), i, object_count)
            : entry(mesh_mats, mesh.scope(), i, mesh_count);
    }
    return out;
}

/* Adds one object to the geometry, with its modifiers, placed by its world
 * transform. */
bool append_object(const File &file, const Block *object_block, Geometry &geometry,
                   std::unordered_map<const Block *, int> &material_index,
                   std::size_t max_triangles, std::size_t &triangles)
{
    const Block *data_block = object_geometry(file, object_block);
    if (!data_block)
        return true;
    const View object = file.view(*object_block);
    const View data = file.view(*data_block);
    const bool text = data_block->code == kCodeCurve;
    RawMesh raw = text ? read_text(file, object, data) : read_mesh(file, data);
    if (!raw.error.empty()) {
        if (text)
            return true; /* the rest of the scene still loads */
        geometry.error = raw.error;
        return false;
    }
    if (raw.faces() == 0)
        return true;
    apply_modifiers(file, object, raw, max_triangles > triangles ? max_triangles - triangles : 0);
    if (raw.faces() == 0)
        return true;
    triangles += triangle_count(raw);
    if (triangles > max_triangles) {
        geometry.error = "The model has more than 4 million triangles.";
        return false;
    }
    const M4 world = world_matrix(file, object);
    const bool mirrored = determinant3(world) < 0.0;

    std::vector<int> slot_materials;
    for (const Block *m : material_slots(file, object, data)) {
        if (!m) {
            slot_materials.push_back(-1);
            continue;
        }
        auto found = material_index.find(m);
        if (found == material_index.end()) {
            found = material_index.emplace(m, static_cast<int>(geometry.materials.size())).first;
            geometry.materials.push_back(read_material(file, *m));
        }
        slot_materials.push_back(found->second);
    }

    const std::size_t position_base = geometry.positions.size();
    std::vector<std::array<double, 3>> placed(raw.positions.size());
    for (std::size_t i = 0; i < raw.positions.size(); ++i) {
        placed[i] = to_title(transform_point(world, raw.positions[i]));
        geometry.positions.push_back(placed[i]);
    }
    const std::size_t face_count = raw.face_offsets.size() - 1;
    /* Area-weighted face normals (Newell), facing out after the transform. */
    std::vector<std::array<double, 3>> face_normals(face_count);
    for (std::size_t f = 0; f < face_count; ++f) {
        std::array<double, 3> n {};
        const int begin = raw.face_offsets[f], end = raw.face_offsets[f + 1];
        for (int c = begin; c < end; ++c) {
            const auto &a = placed[static_cast<std::size_t>(raw.corner_verts[static_cast<std::size_t>(c)])];
            const auto &b = placed[static_cast<std::size_t>(
                raw.corner_verts[static_cast<std::size_t>(c + 1 < end ? c + 1 : begin)])];
            n[0] += (a[1] - b[1]) * (a[2] + b[2]);
            n[1] += (a[2] - b[2]) * (a[0] + b[0]);
            n[2] += (a[0] - b[0]) * (a[1] + b[1]);
        }
        /* The turn into title axes keeps the outward side; a mirroring
         * transform turns the counter-clockwise front inwards. */
        const double sign = mirrored ? -1.0 : 1.0;
        face_normals[f] = {n[0] * sign, n[1] * sign, n[2] * sign};
    }
    auto unit = [](std::array<double, 3> v, std::array<double, 3> fallback) {
        const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (length < 1.0e-12)
            return fallback;
        return std::array<double, 3> {v[0] / length, v[1] / length, v[2] / length};
    };
    const bool all_smooth = raw.face_smooth.empty();
    auto smooth = [&](std::size_t f) { return all_smooth || raw.face_smooth[f] != 0; };
    /* Smooth faces share their vertices' normals; past the legacy auto
     * smooth angle a face keeps its own side. */
    std::vector<std::vector<std::uint32_t>> faces_at(raw.positions.size());
    for (std::size_t f = 0; f < face_count; ++f)
        if (smooth(f))
            for (int c = raw.face_offsets[f]; c < raw.face_offsets[f + 1]; ++c)
                faces_at[static_cast<std::size_t>(raw.corner_verts[static_cast<std::size_t>(c)])]
                    .push_back(static_cast<std::uint32_t>(f));
    const bool by_angle = raw.smooth_angle < kPi - 1.0e-6;
    const double min_cos = std::cos(raw.smooth_angle);
    std::vector<int> vertex_normal(raw.positions.size(), -1);
    /* Around a vertex with sharp edges, the faces that reach each other
     * without crossing one share a normal. */
    std::vector<std::uint8_t> has_sharp(raw.sharp_edges.empty() ? 0 : raw.positions.size());
    for (const std::uint64_t key : raw.sharp_edges)
        for (const std::uint64_t v : {key >> 32, key & 0xFFFFFFFFu})
            if (v < has_sharp.size())
                has_sharp[static_cast<std::size_t>(v)] = 1;
    std::unordered_map<std::uint64_t, int> fan_normal; /* by vertex and first face */
    auto edges_at = [&](std::uint32_t f, int v) {
        const int begin = raw.face_offsets[f], end = raw.face_offsets[f + 1];
        std::array<std::uint64_t, 2> edges {};
        for (int c = begin; c < end; ++c)
            if (raw.corner_verts[static_cast<std::size_t>(c)] == v)
                edges = {edge_key(v, raw.corner_verts[static_cast<std::size_t>(c > begin ? c - 1 : end - 1)]),
                         edge_key(v, raw.corner_verts[static_cast<std::size_t>(c + 1 < end ? c + 1 : begin)])};
        return edges;
    };
    auto fan_of = [&](std::uint32_t f, std::size_t v) {
        const std::vector<std::uint32_t> &around = faces_at[v];
        std::vector<std::array<std::uint64_t, 2>> edges;
        for (const std::uint32_t other : around)
            edges.push_back(edges_at(other, static_cast<int>(v)));
        std::vector<std::uint8_t> in(around.size());
        std::vector<std::size_t> open;
        for (std::size_t i = 0; i < around.size(); ++i)
            if (around[i] == f && !in[i]) {
                in[i] = 1;
                open.push_back(i);
            }
        while (!open.empty()) {
            const std::size_t from = open.back();
            open.pop_back();
            for (const std::uint64_t edge : edges[from]) {
                if (raw.sharp_edges.count(edge))
                    continue;
                for (std::size_t i = 0; i < around.size(); ++i)
                    if (!in[i] && (edges[i][0] == edge || edges[i][1] == edge)) {
                        in[i] = 1;
                        open.push_back(i);
                    }
            }
        }
        std::vector<std::uint32_t> fan;
        for (std::size_t i = 0; i < around.size(); ++i)
            if (in[i])
                fan.push_back(around[i]);
        return fan;
    };
    /* Blender keeps a UV per face corner; corners of a vertex with the same
     * UV share one, so smooth faces can share their vertices. */
    const bool has_uvs = raw.uvs.size() == raw.corner_verts.size();
    std::vector<int> corner_uv;
    if (has_uvs) {
        corner_uv.resize(raw.uvs.size());
        std::unordered_map<std::uint64_t, int> shared;
        shared.reserve(raw.uvs.size());
        for (std::size_t c = 0; c < raw.uvs.size(); ++c) {
            std::uint32_t u = 0, v = 0;
            std::memcpy(&u, &raw.uvs[c][0], sizeof(u));
            std::memcpy(&v, &raw.uvs[c][1], sizeof(v));
            const std::uint64_t key =
                (static_cast<std::uint64_t>(static_cast<std::uint32_t>(raw.corner_verts[c])) * 0x9E3779B97F4A7C15ull) ^
                (static_cast<std::uint64_t>(u) << 32 | v);
            auto found = shared.find(key);
            const auto &uv = raw.uvs[c];
            if (found != shared.end()) {
                const auto &known = geometry.uvs[static_cast<std::size_t>(found->second)];
                if (known[0] == uv[0] && known[1] == uv[1]) {
                    corner_uv[c] = found->second;
                    continue;
                }
            }
            corner_uv[c] = static_cast<int>(geometry.uvs.size());
            geometry.uvs.push_back({uv[0], uv[1]});
            shared.emplace(key, corner_uv[c]);
        }
    }

    for (std::size_t f = 0; f < face_count; ++f) {
        const int begin = raw.face_offsets[f], end = raw.face_offsets[f + 1];
        if (end - begin < 3)
            continue;
        const auto face_unit = unit(face_normals[f], {0.0, 0.0, -1.0});
        int flat_normal = -1;
        auto corner_of = [&](int c) {
            const auto v = static_cast<std::size_t>(raw.corner_verts[static_cast<std::size_t>(c)]);
            Geometry::Corner corner;
            corner.position = static_cast<int>(position_base + v);
            corner.uv = has_uvs ? corner_uv[static_cast<std::size_t>(c)] : -1;
            if (!smooth(f)) {
                if (flat_normal < 0) {
                    flat_normal = static_cast<int>(geometry.normals.size());
                    geometry.normals.push_back(face_unit);
                }
                corner.normal = flat_normal;
            } else if (!by_angle && !has_sharp.empty() && has_sharp[v]) {
                const std::vector<std::uint32_t> fan = fan_of(static_cast<std::uint32_t>(f), v);
                const std::uint64_t key = (static_cast<std::uint64_t>(v) << 32) |
                                          *std::min_element(fan.begin(), fan.end());
                const auto [known, added] = fan_normal.emplace(key, static_cast<int>(geometry.normals.size()));
                if (added) {
                    std::array<double, 3> sum {};
                    for (const std::uint32_t other : fan)
                        for (std::size_t i = 0; i < 3; ++i)
                            sum[i] += face_normals[other][i];
                    geometry.normals.push_back(unit(sum, face_unit));
                }
                corner.normal = known->second;
            } else if (!by_angle) {
                if (vertex_normal[v] < 0) {
                    std::array<double, 3> sum {};
                    for (const std::uint32_t other : faces_at[v])
                        for (int i = 0; i < 3; ++i)
                            sum[static_cast<std::size_t>(i)] += face_normals[other][static_cast<std::size_t>(i)];
                    vertex_normal[v] = static_cast<int>(geometry.normals.size());
                    geometry.normals.push_back(unit(sum, face_unit));
                }
                corner.normal = vertex_normal[v];
            } else {
                std::array<double, 3> sum {};
                const std::vector<std::uint32_t> fan = !has_sharp.empty() && has_sharp[v]
                    ? fan_of(static_cast<std::uint32_t>(f), v) : faces_at[v];
                for (const std::uint32_t other : fan) {
                    const auto o = unit(face_normals[other], face_unit);
                    if (o[0] * face_unit[0] + o[1] * face_unit[1] + o[2] * face_unit[2] >= min_cos - 1.0e-9)
                        for (int i = 0; i < 3; ++i)
                            sum[static_cast<std::size_t>(i)] += face_normals[other][static_cast<std::size_t>(i)];
                }
                corner.normal = static_cast<int>(geometry.normals.size());
                geometry.normals.push_back(unit(sum, face_unit));
            }
            return corner;
        };
        int material = -1;
        if (!slot_materials.empty()) {
            const int slot = f < raw.face_materials.size() ? raw.face_materials[f] : 0;
            material = slot_materials[static_cast<std::size_t>(std::clamp(slot, 0, static_cast<int>(slot_materials.size()) - 1))];
        }
        const Geometry::Corner first = corner_of(begin);
        Geometry::Corner previous = corner_of(begin + 1);
        for (int c = begin + 2; c < end; ++c) {
            const Geometry::Corner next = corner_of(c);
            geometry.corners.push_back(first);
            /* The turn into title axes keeps Blender's counter-clockwise
             * front; a mirroring transform reverses it. */
            if (mirrored) {
                geometry.corners.push_back(next);
                geometry.corners.push_back(previous);
            } else {
                geometry.corners.push_back(previous);
                geometry.corners.push_back(next);
            }
            geometry.triangle_material.push_back(material);
            previous = next;
        }
    }
    return true;
}

} // namespace

bool is_blend_path(const std::string &path)
{
    return QFileInfo(QString::fromUtf8(path.c_str())).suffix().compare(
               QStringLiteral("blend"), Qt::CaseInsensitive) == 0;
}

SceneListing list_objects(const QString &path)
{
    SceneListing listing;
    File file;
    if (!file.open(path, listing.error))
        return listing;
    for (const SceneEntry &entry : scene_objects(file)) {
        const Block *data = object_geometry(file, entry.object);
        if (!data)
            continue;
        const View object = file.view(*entry.object);
        SceneObject item;
        item.name = object.id_name();
        item.hidden_in_render = entry.hidden;
        item.is_text = data->code == kCodeCurve;
        if (!item.is_text) {
            const RawMesh raw = read_mesh(file, file.view(*data));
            item.triangle_count = raw.error.empty() ? triangle_count(raw) : 0;
        }
        item.skipped_modifiers = skipped_modifiers(file, object);
        listing.objects.push_back(item);
    }
    read_lights_and_cameras(file, listing);
    auto by_name = [](const auto &a, const auto &b) {
        return QString::fromUtf8(a.name.c_str()).compare(
                   QString::fromUtf8(b.name.c_str()), Qt::CaseInsensitive) < 0;
    };
    std::sort(listing.objects.begin(), listing.objects.end(), by_name);
    std::sort(listing.lights.begin(), listing.lights.end(), by_name);
    std::sort(listing.cameras.begin(), listing.cameras.end(), by_name);
    return listing;
}

std::vector<std::pair<QString, QString>> external_files(const QString &path)
{
    std::vector<std::pair<QString, QString>> out;
    File file;
    std::string error;
    if (!file.open(path, error))
        return out;
    std::set<QString> names;
    for (const Block &block : file.blocks) {
        const bool image = block.code == kCodeImage;
        if (!image && block.code != kCodeFont)
            continue;
        const View view = file.view(block);
        if (!view)
            continue;
        View packed = view.deref("packedfile");
        if (!packed)
            for_each_item(file, view.sub("packedfiles"), [&](const View &item, std::uint64_t) {
                if (!packed)
                    packed = item.deref("packedfile");
            });
        if (packed)
            continue;
        const QString name = QString::fromUtf8(
            view.text(view.has("filepath") ? "filepath" : "name").c_str()).replace('\\', '/');
        const QString found = scene_file(file, name);
        const QString base = QFileInfo(name).fileName();
        if (!found.isEmpty() && names.insert(base.toLower()).second)
            out.emplace_back(base, found);
    }
    return out;
}

Geometry read_geometry(const QString &path, const std::string &object_names,
                       std::size_t max_triangles)
{
    Geometry geometry;
    File file;
    if (!file.open(path, geometry.error))
        return geometry;
    std::unordered_set<std::string> wanted;
    for (const QString &name : QString::fromUtf8(object_names.c_str()).split(
             QLatin1Char('\n'), Qt::SkipEmptyParts))
        wanted.insert(name.toStdString());
    std::unordered_map<const Block *, int> material_index;
    std::size_t triangles = 0;
    for (const SceneEntry &entry : scene_objects(file)) {
        if (wanted.empty() ? entry.hidden
                           : !wanted.count(file.view(*entry.object).id_name()))
            continue;
        if (!append_object(file, entry.object, geometry, material_index, max_triangles, triangles))
            return geometry;
    }
    geometry.missing_textures.assign(file.missing_images.begin(), file.missing_images.end());
    if (geometry.corners.empty() && geometry.error.empty())
        geometry.error = wanted.empty() ? "The scene has no mesh objects to show."
                                        : "The chosen objects are not in the scene.";
    return geometry;
}

} // namespace fxm::object3d::blend
