#include "common/ApiNames.h"

#include <utility>

namespace apex3 {
namespace apinames {

namespace {

struct Mapping {
    const char* legacy;
    const char* canonical;
};

// Legacy -> canonical. Namespace aliases are handled by the same table;
// `canonicalFieldFor` extracts only the member part.
const Mapping kMappings[] = {
    { "string.upper", "text.upper" },
    { "string.lower", "text.lower" },
    { "string.trim", "text.trim" },
    { "string.split", "text.split" },
    { "string.join", "text.join" },
    { "string.replace", "text.replace" },
    { "string.indexOf", "text.pos" },
    { "string.contains", "text.has" },
    { "string.startsWith", "text.starts" },
    { "string.endsWith", "text.ends" },
    { "string.slice", "text.slice" },
    { "string.repeat", "text.repeat" },
    { "string.padLeft", "text.pad" },
    { "string.padRight", "text.pad" },
    // `of` is a reserved word in the lexer, so the canonical form is `num`.
    { "string.toInt", "math.num" },
    { "string.toFloat", "math.num" },
    { "string.slug", "text.slug" },
    { "string.truncate", "text.truncate" },
    { "string.words", "text.words" },
    { "string.lines", "text.lines" },
    { "string.camel", "text.camel" },
    { "string.snake", "text.snake" },
    { "string.reverse", "text.reverse" },
    { "string.format", "text.format" },
    { "string.html", "html.escape" },
    { "string.htmlAttr", "html.attr" },

    { "array.push", "arr.add" },
    { "array.pop", "arr.pop" },
    { "array.insert", "arr.put" },
    { "array.remove", "arr.del" },
    { "array.indexOf", "arr.pos" },
    { "array.contains", "arr.has" },
    { "array.sort", "arr.sort" },
    { "array.reverse", "arr.reverse" },
    { "array.slice", "arr.slice" },
    { "array.concat", "arr.join" },
    { "array.clear", "arr.clear" },
    { "array.map", "arr.map" },
    { "array.filter", "arr.filter" },
    { "array.reduce", "arr.reduce" },
    { "array.find", "arr.find" },
    { "array.some", "arr.some" },
    { "array.every", "arr.every" },
    { "array.unique", "arr.unique" },
    { "array.first", "arr.first" },
    { "array.last", "arr.last" },
    { "array.flatten", "arr.flatten" },
    { "array.chunk", "arr.chunk" },
    { "array.zip", "arr.zip" },

    { "math.random", "math.rand" },
    { "math.randomInt", "math.randInt" },

    { "time.now", "clock.now" },
    { "time.today", "clock.today" },
    { "time.epoch", "clock.epoch" },
    { "time.format", "clock.fmt" },
    { "time.parse", "clock.parse" },
    { "time.sleep", "clock.sleep" },
    { "time.setTimeout", "clock.after" },
    { "time.setInterval", "clock.repeat" },
    { "time.clearTimeout", "clock.stopAfter" },
    { "time.clearInterval", "clock.stopRepeat" },

    { "json.stringify", "json.write" },
    { "json.parse", "json.read" },

    { "fs.readFile", "fs.read" },
    { "fs.writeFile", "fs.write" },
    { "fs.appendFile", "fs.append" },
    { "fs.exists", "fs.has" },
    { "fs.mkdir", "fs.make" },
    { "fs.glob", "fs.find" },

    { "path.dirname", "path.dir" },
    { "path.basename", "path.base" },
    { "path.normalize", "path.norm" },

    { "http.get", "net.get" },
    { "http.post", "net.post" },
    { "http.put", "net.put" },
    { "http.delete", "net.del" },
    { "http.request", "net.request" },

    { "sqlite.version", "sql.version" },
    { "sqlite.open", "sql.open" },
    { "sqlite.close", "sql.close" },
    { "sqlite.exec", "sql.exec" },
    { "sqlite.query", "sql.query" },
    { "sqlite.lastId", "sql.lastId" },
    { "sqlite.changes", "sql.changes" },

    { "crypto.hmacSha256", "crypto.hmac" },
    { "crypto.randomBytes", "crypto.random" },
    { "crypto.constantTimeEquals", "crypto.eq" },
    { "crypto.base64Encode", "enc.b64" },
    { "crypto.base64Decode", "enc.unb64" },
    { "crypto.passwordHash", "crypto.hash" },
    { "crypto.passwordVerify", "crypto.verify" },

    { "encoding.urlEncode", "enc.url" },
    { "encoding.urlDecode", "enc.unurl" },
    { "encoding.hex", "enc.hex" },
    { "encoding.unhex", "enc.unhex" },

    { "response.json", "res.json" },
    { "validation.required", "check.required" },
    { "validation.email", "check.email" },
    { "validation.min", "check.min" },
    { "validation.max", "check.max" },
    { "validation.int", "check.int" },
    { "validation.range", "check.range" },
    { "validation.regex", "check.regex" },
    { "validation.oneOf", "check.oneOf" },
    { "validation.url", "check.url" },
    { "validation.collect", "check.collect" },
    { "validation.all", "check.all" },
    { "validation.any", "check.any" },

    { "console.log", "log.print" },
    { "console.warn", "log.warn" },
    { "console.error", "log.error" },
    { "console.info", "log.info" },
    { "console.debug", "log.debug" },
    { "console.table", "log.table" },
    { "console.clear", "log.clear" },

    { "security.csrfToken", "csrf.token" },
    { "security.csrfVerify", "csrf.verify" },
    { "security.csrfField", "csrf.field" },

    { "requests.json", "req.json" },

    { "sys.version", "sys.version" },
    { "process.env", "sys.env" },
    { "process.platform", "sys.platform" },
    { "process.pid", "sys.pid" },
    { "process.exit", "sys.exit" },
    { "process.version", "sys.version" },
    { "process.run", "sys.run" },
    { "process.shell", "sys.shell" },
    { "process.spawn", "sys.spawn" },
    { "process.wait", "sys.wait" },
    { "process.kill", "sys.kill" },
    { "os.homedir", "sys.home" },
    { "os.tmpdir", "sys.tmp" },
    { "os.uptime", "sys.uptime" },
    { "os.arch", "sys.arch" },

    { "vm.memoryInfo", "vm.memory" },
    { "Apex3.Info", "app.info" },

    // Legacy global functions -> canonical `konu.eylem` addresses. The globals
    // themselves stay registered unchanged in both engines; this table only
    // teaches lint/help where the modern spelling lives.
    { "Write", "io.write" },
    { "str", "conv.str" },
    { "len", "conv.len" },
    { "int", "conv.int" },
    { "esc", "html.escape" },
    { "now", "clock.now" },
    { "gc", "vm.gc" },
    { "header", "req.header" },
    { "query", "req.query" },
    { "param", "route.param" },
    { "body", "req.body" },
    { "form", "req.form" },
    { "files", "req.files" },
    { "file", "req.file" },
    { "exec", "sys.shell" },
    { "status", "res.status" },
    { "setHeader", "res.header" },
    { "cookie", "req.cookie" },
    { "setCookie", "res.cookie" },
    { "session", "sessions.get" },
    { "setSession", "sessions.set" },
    { "destroySession", "sessions.clear" },
    { "session_regenerate_id", "sessions.regenerate" },
    { "session_has", "sessions.has" },
    { "session_touch", "sessions.touch" },
    { "flash_set", "sessions.flashSet" },
    { "flash_get", "sessions.flashGet" },
    { "csrf_token", "csrf.token" },
    { "csrf_verify", "csrf.verify" },
    { "redirect", "res.redirect" },
    { "Error", "err.make" },
    { "TypeError", "err.type" },
    { "RangeError", "err.range" },
    { "setTimeout", "clock.after" },
    { "setInterval", "clock.repeat" },
    { "clearTimeout", "clock.stopAfter" },
    { "clearInterval", "clock.stopRepeat" },
};

const int kMappingCount = static_cast<int>(sizeof(kMappings) / sizeof(kMappings[0]));

// Canonical-only APIs (no legacy namespace to derive them from). Keeping this
// next to the alias table makes `apex3 help api` and tests cover every API.
const char* const kCanonicalNames[] = {
    "req.json", "res.json",
    "req.header", "req.query", "req.body", "req.method", "req.path",
    "req.form", "req.file", "req.files", "req.cookie", "req.ip", "req.userAgent",
    "req.protocol", "req.host", "req.secure", "req.url",
    "res.status", "res.header", "res.send",
    "res.redirect", "res.cookie", "res.type",
    "cache.set", "cache.get", "cache.has", "cache.del", "cache.clear",
    "cache.keys", "cache.size", "cache.ttl", "cache.incr", "cache.expire",
    "cache.save", "cache.load",
    "csrf.token", "csrf.verify", "csrf.field",
    "sessions.regenerate", "sessions.storeSet", "sessions.storeGet",
    "sessions.storeDel", "sessions.storeClear",
    "sessions.get", "sessions.set", "sessions.has", "sessions.id",
    "sessions.del", "sessions.clear",
    "sessions.touch", "sessions.flashSet", "sessions.flashGet",
    "crypto.sha256", "crypto.hmac", "crypto.random", "crypto.eq",
    "crypto.hash", "crypto.verify",
    "crypto.uuid", "crypto.sign", "crypto.check",
    "enc.b64", "enc.unb64", "enc.url", "enc.unurl", "enc.hex", "enc.unhex",
    "html.escape", "html.attr", "text.slug", "text.truncate",
    "check.required", "check.email", "check.min", "check.max", "check.int",
    "check.range", "check.regex", "check.oneOf", "check.url", "check.collect",
    "check.all", "check.any",
    "upload.has", "upload.info", "upload.save",
    "db.open", "db.close", "db.exec", "db.query", "db.transaction",
    "db.lastId", "db.changes", "db.first", "db.scalar", "db.poolStats",
    "db.savepoint", "db.release", "db.rollbackTo",
    "db.drivers", "db.driver", "db.version",
    "csv.parse", "csv.stringify", "csv.objects", "csv.fromObjects",
    "json.merge", "json.keys", "json.values",
    "json.get", "json.has", "json.set", "json.del",
    "fs.readJson", "fs.writeJson",
    "fs.readLines", "fs.writeLines", "fs.move",
    "route.get", "route.post", "route.put", "route.delete", "route.patch",
    "route.any", "route.param", "route.fallback",
    "fs.append", "fs.list", "fs.stat", "fs.remove", "fs.copy", "fs.glob",
    "path.join", "path.ext", "net.download",
    "net.patch", "net.head", "net.json",
    "qs.parse", "qs.stringify", "url.parse", "url.build",
    "vm.gc", "vm.memory",
    "math.abs", "math.floor", "math.ceil", "math.round", "math.trunc",
    "math.sign", "math.min", "math.max", "math.pow", "math.sqrt",
    "math.clamp", "math.lerp",
    "math.sum", "math.avg", "math.median",
    "math.stddev", "math.variance", "math.percentile",
    "math.gcd", "math.lcm", "math.roundTo",
    "text.title", "text.count", "text.match",
    "clock.diff", "clock.add", "clock.weekday", "clock.iso", "clock.fromEpoch",
    "arr.groupBy", "arr.flatMap", "arr.count", "arr.partition",
    "arr.union", "arr.intersect", "arr.diff", "arr.range", "arr.shuffle",
    "xml.read", "xml.name", "xml.text", "xml.attr", "xml.children", "xml.get",
    "log.print", "log.error", "log.warn", "log.info", "log.debug",
    "log.table", "log.clear", "log.audit", "log.time", "log.timeEnd",
    "rate.limit", "rate.count", "rate.clear", "rate.peek",
    "ws.clients", "ws.send", "ws.broadcast",
    "ws.room", "ws.join", "ws.leave",
    "ws.on", "ws.emit", "ws.off",
    "tpl.partial", "tpl.layout",
    "i18n.t", "mail.send", "cron.every", "cron.cancel",
    "app.config", "app.info",
    "io.write",
    "conv.str", "conv.int", "conv.len",
    "err.make", "err.type", "err.range",
    "test.eq", "test.ok", "test.no", "test.fail",

    // Phase 42 — `konu.eylem` API expansion. Canonical-only: no legacy spelling
    // exists, so both engines register the exact names listed here.
    "json.pretty", "json.clone",
    "path.abs", "path.isAbs", "path.relative", "path.sep",
    "url.join", "url.encodeQuery",
    "mail.validate",
    "cron.once",
    "i18n.has", "i18n.locale",
    "test.contains", "test.throws",
    "regex.test", "regex.match", "regex.replace", "regex.split",
    "cache.remember",
    "res.file", "res.download",
    "req.accepts", "req.isJson",
    "fs.safeWrite",
    "db.count", "db.exists", "db.upsert",
    "arr.sortBy", "arr.uniqueBy", "arr.min", "arr.max",
    "ws.roomClients", "ws.disconnect",
    "crypto.pbkdf2", "crypto.aesEncrypt", "crypto.aesDecrypt",
    "tpl.render",
    "upload.meta",

    // Phase 44 — remaining standalone `konu.eylem` addresses. Canonical-only;
    // each entry is implemented in both engines with the same signature.
    "req.input", "req.all", "req.headers", "req.cookies",
    "res.render", "res.noCache", "res.clearCookie", "res.securityHeaders",
    "app.health", "app.metrics", "app.setting", "app.debug",
    "check.validate", "html.sanitize",
    "db.paginate", "db.execMany", "log.with",
    "arr.pluck", "arr.indexBy", "json.path",
    "i18n.plural", "i18n.formatDate",
    "crypto.jwtSign", "crypto.jwtVerify", "crypto.randomInt",
    "mail.queue", "mail.template", "mail.attach",
    "net.retry",
    "fs.atomicWrite", "fs.temp", "fs.size", "fs.ensureDir",
    "cron.list", "cron.status",
    "sessions.count", "sessions.keys",
    "tpl.exists", "tpl.setGlobal",
    "upload.validate", "text.mask", "text.normalize",
};
const int kCanonicalNameCount =
    static_cast<int>(sizeof(kCanonicalNames) / sizeof(kCanonicalNames[0]));

std::string afterDot(const std::string& name) {
    std::size_t pos = name.rfind('.');
    return pos == std::string::npos ? name : name.substr(pos + 1);
}

} // namespace

std::string canonicalFor(const std::string& qualifiedName) {
    for (int i = 0; i < kMappingCount; ++i) {
        if (qualifiedName == kMappings[i].legacy) return kMappings[i].canonical;
    }
    return qualifiedName;
}

std::string canonicalFieldFor(const std::string& qualifiedName) {
    std::string canonical = canonicalFor(qualifiedName);
    std::string field = afterDot(canonical);
    return field == afterDot(qualifiedName) ? std::string() : field;
}

std::string canonicalNamespaceFor(const std::string& namespaceName) {
    std::string canonical = canonicalFor(namespaceName + ".__probe__");
    if (canonical == namespaceName + ".__probe__") return std::string();
    std::size_t pos = canonical.rfind('.');
    std::string ns = pos == std::string::npos ? canonical : canonical.substr(0, pos);
    return ns == namespaceName ? std::string() : ns;
}

std::vector<std::string> aliasesOf(const std::string& canonicalName) {
    std::vector<std::string> out;
    for (int i = 0; i < kMappingCount; ++i) {
        if (std::string(kMappings[i].canonical) == canonicalName)
            out.push_back(kMappings[i].legacy);
    }
    return out;
}

std::string suggestionFor(const std::string& qualifiedName) {
    std::string canonical = canonicalFor(qualifiedName);
    return canonical == qualifiedName ? std::string() : canonical;
}

std::vector<std::pair<std::string, std::string> > allMappings() {
    std::vector<std::pair<std::string, std::string> > out;
    for (int i = 0; i < kMappingCount; ++i)
        out.push_back(std::make_pair(std::string(kMappings[i].legacy),
                                     std::string(kMappings[i].canonical)));
    return out;
}

std::vector<std::string> allCanonicalNames() {
    std::vector<std::string> out;
    for (int i = 0; i < kCanonicalNameCount; ++i)
        out.push_back(kCanonicalNames[i]);
    return out;
}

bool isCanonicalName(const std::string& qualifiedName) {
    for (int i = 0; i < kCanonicalNameCount; ++i) {
        if (qualifiedName == kCanonicalNames[i]) return true;
    }
    return false;
}

std::vector<Alias> aliasesForNamespace(const std::string& legacyNamespace) {
    std::vector<Alias> out;
    std::string prefix = legacyNamespace + ".";
    for (int i = 0; i < kMappingCount; ++i) {
        std::string legacy(kMappings[i].legacy);
        if (legacy.compare(0, prefix.size(), prefix) != 0) continue;
        std::string canonical(kMappings[i].canonical);
        std::size_t dot = canonical.rfind('.');
        if (dot == std::string::npos) continue;
        Alias entry;
        entry.legacyField = legacy.substr(prefix.size());
        entry.canonicalNamespace = canonical.substr(0, dot);
        entry.canonicalField = canonical.substr(dot + 1);
        out.push_back(entry);
    }
    return out;
}

std::vector<std::string> allLegacyNamespaces() {
    std::vector<std::string> out;
    for (int i = 0; i < kMappingCount; ++i) {
        std::string legacy(kMappings[i].legacy);
        std::size_t legacyDot = legacy.find('.');
        if (legacyDot == std::string::npos) continue; // global helper
        std::string canonical(kMappings[i].canonical);
        if (canonical.find('.') == std::string::npos) continue;
        std::string ns = legacy.substr(0, legacyDot);
        bool seen = false;
        for (std::size_t j = 0; j < out.size(); ++j) {
            if (out[j] == ns) seen = true;
        }
        if (!seen) out.push_back(ns);
    }
    return out;
}

} // namespace apinames
} // namespace apex3
