#include "style_runtime_types.h"
#include "style_source_limits.h"
#include "style_source_block_index.h"
#include "media_condition_allocation_scope.h"
#include <type_traits>
#include "css_component_tokens.h"
#include "css_important.h"
#include "css_single_identifier.h"
#include "supports_condition.h"
#include "paused_keyframes.h"
#include "style_property_registry_internal.h"
#include "../css/linear_gradient.h"
#include <string_view>
#include <cctype>
#include <limits>

namespace {
struct source_budget_exhausted {};
static void source_charge(size_t& used, size_t amount, size_t limit) {
    if (used > limit || amount > limit - used) throw source_budget_exhausted{};
    used += amount;
}
static void source_work_add(size_t& used, size_t amount) noexcept {
    const size_t maximum = static_cast<size_t>(-1);
    used = amount > maximum - used ? maximum : used + amount;
}
static size_t source_charge_bytes(const char* source, style_source_budget_s& budget) {
    if (budget.source_bytes > budget.source_bytes_limit) throw source_budget_exhausted{};
    size_t remaining = budget.source_bytes_limit - budget.source_bytes;
    // Preserve the compiler's signed byte-coordinate range even with custom limits.
    if (remaining > static_cast<size_t>(INT32_MAX)) remaining = INT32_MAX;
    size_t size = 0;
    while (source[size]) {
        if (size == remaining) throw source_budget_exhausted{};
        ++size;
    }
    source_charge(budget.source_bytes, size, budget.source_bytes_limit);
    return size;
}
}

// ═══ Comment removal (port of TextSplitter.RemoveComments) ════════════

static std::string remove_comments_accounted(const std::string& source, style_source_accounting_s* accounting) {
    std::string output = source;
    css_component_lexer lexer(source.data(), source.size());
    for (;;) {
        const auto token = lexer.next();
        if (token.kind == css_variable_token_kind::end) break;
        if (accounting && token.kind == css_variable_token_kind::error)
            accounting->incomplete(style_source_loss::incomplete_parse);
        // Include an EOF comment (the lexer reports it as error for variables).
        // Atomic strings and URL tokens protect comment-looking bytes inside.
        if (token.begin + 1 < source.size() && source[token.begin] == '/' && source[token.begin + 1] == '*')
            for (size_t i = token.begin; i < token.end; ++i)
                if (output[i] != '\n') output[i] = ' ';
    }
    return output;
}

std::string text_splitter_remove_comments(const std::string& source) {
    return remove_comments_accounted(source,nullptr);
}

// ═══ Internal compilation result ═══════════════════════════════════════

struct declaration_compilation_result {
    bool typography_discarded = false;
    std::vector<compiled_property_declaration_s> properties;
    std::vector<custom_property_declaration_s> custom;
    std::vector<compiled_content_declaration_s> content;
    std::vector<compiled_shorthand_declaration_s> shorthands;
};

// Checked admission of the retained selector/declaration expansion. Source
// units do not bound this product. Include structures and all copied strings.
static size_t source_product(size_t a,size_t b) {
    size_t result=0;
    if (!style_source_expansion_product(a,b,result)) throw source_budget_exhausted{};
    return result;
}
static void charge_expansion(const declaration_compilation_result& d,size_t selectors,
    bool rules,style_source_budget_s& budget,style_source_accounting_s& accounting) {
    size_t count=0,bytes=0;
    auto add=[&](size_t n){source_charge(bytes,n,static_cast<size_t>(-1));};
    auto str=[&](const std::string& v){add(v.size());add(1);};
    auto entries=[&](size_t n,size_t width){source_charge(count,n,static_cast<size_t>(-1));add(source_product(n,width));};
    entries(d.properties.size(),sizeof(compiled_property_declaration_s));
    for(const auto& v:d.properties){str(v.value.typed_value);str(v.value.typography_source);str(v.value.deferred_source);}
    entries(d.custom.size(),sizeof(custom_property_declaration_s));
    for(const auto& v:d.custom){str(v.name);str(v.source);if(v.original_source)str(*v.original_source);}
    entries(d.content.size(),sizeof(compiled_content_declaration_s));for(const auto& v:d.content)str(v.source);
    entries(d.shorthands.size(),sizeof(compiled_shorthand_declaration_s));for(const auto& v:d.shorthands){str(v.name);str(v.source);}
    const auto expanded=source_product(count,selectors);
    size_t retained=source_product(bytes,selectors);
    if(rules)source_charge(retained,source_product(selectors,sizeof(compiled_rule_s)),static_cast<size_t>(-1));
    // Caller supplies a staged budget; rejection cannot mutate published usage.
    source_charge(budget.compiled_rules,rules?selectors:0,
        budget.compiled_rules_limit<budget.rules_limit?budget.compiled_rules_limit:budget.rules_limit);
    source_charge(budget.expanded_declarations,expanded,
        budget.expanded_declarations_limit<budget.declarations_limit?budget.expanded_declarations_limit:budget.declarations_limit);
    source_charge(budget.compiled_bytes,retained,budget.compiled_bytes_limit);
    accounting.compiled_rules+=rules?selectors:0;
    accounting.expanded_declarations+=expanded;
    accounting.compiled_bytes+=retained;
}

// ═══ Internal helpers ═══════════════════════════════════════════════════

static void skip_whitespace(const std::string& source, int32_t& index, int32_t end) {
    while (index < end && std::isspace(static_cast<unsigned char>(source[index]))) {
        index++;
    }
}

static int32_t find_open_brace(const std::string& source, int32_t start, int32_t end) {
    css_component_lexer lexer(source.data(), static_cast<size_t>(end), static_cast<size_t>(start));
    std::vector<char> blocks;
    for (;;) {
        const auto token = lexer.next();
        if (token.kind == css_variable_token_kind::end) return -1;
        if (blocks.empty() && token.delimiter == '{') return static_cast<int32_t>(token.begin);
        if (token.kind == css_variable_token_kind::open || token.kind == css_variable_token_kind::function)
            blocks.push_back(token.delimiter);
        else if (token.kind == css_variable_token_kind::close && !blocks.empty()) {
            const char opening = blocks.back();
            const char closing = opening == '(' ? ')' : opening == '[' ? ']' : '}';
            if (token.delimiter == closing) blocks.pop_back();
        }
    }
}

static int32_t find_at_rule_delimiter(const std::string& source, int32_t start, int32_t end) {
    css_component_lexer lexer(source.data(), static_cast<size_t>(end), static_cast<size_t>(start));
    std::vector<char> blocks;
    for (;;) {
        const auto token = lexer.next();
        if (token.kind == css_variable_token_kind::end) return -1;
        // Use component tokens rather than raw characters: a bad-string ends
        // at newline, and even a bad-url is consumed as one atomic token.
        if (blocks.empty() && (token.delimiter == ';' || token.delimiter == '{'))
            return static_cast<int32_t>(token.begin);
        if (token.kind == css_variable_token_kind::open || token.kind == css_variable_token_kind::function)
            blocks.push_back(token.delimiter);
        else if (token.kind == css_variable_token_kind::close && !blocks.empty()) {
            const char opening = blocks.back();
            const char closing = opening == '(' ? ')' : opening == '[' ? ']' : '}';
            if (token.delimiter == closing) blocks.pop_back();
        }
    }
}

static bool contains_variable(const std::string& s) {
    return variable_has_reference(s);
}

struct declaration_span {
    size_t begin = 0, end = 0, colon = std::string::npos;
    bool valid = true;
};
static std::vector<declaration_span> declaration_spans(const std::string& source, style_source_budget_s& budget, style_source_work_s* work) {
    // Delimit only source tokens. Punctuation decoded from a name is data,
    // never a colon/semicolon/brace to be interpreted a second time.
    css_component_lexer lexer(source.data(), source.size());
    std::vector<declaration_span> spans;
    std::vector<char> blocks;
    declaration_span current;
    for (;;) {
        const auto token = lexer.next();
        if (token.kind == css_variable_token_kind::end ||
            (blocks.empty() && token.delimiter == ';')) {
            current.end = token.begin;
            bool nonempty = false;
            for (size_t i = current.begin; i < current.end; ++i)
                if (!std::isspace(static_cast<unsigned char>(source[i]))) { nonempty = true; break; }
            if (nonempty) {
                source_charge(budget.declarations, 1, budget.declarations_limit);
                if (work) source_work_add(work->work_declaration_spans, 1);
                spans.push_back(current);
            }
            if (token.kind == css_variable_token_kind::end) return spans;
            current = declaration_span{};
            current.begin = token.end;
            continue;
        }
        if (token.kind == css_variable_token_kind::error) current.valid = false;
        if (blocks.empty() && token.delimiter == ':' && current.colon == std::string::npos)
            current.colon = token.begin;
        if (token.kind == css_variable_token_kind::open || token.kind == css_variable_token_kind::function)
            blocks.push_back(token.delimiter == '(' ? ')' : token.delimiter == '[' ? ']' : '}');
        else if (token.kind == css_variable_token_kind::close) {
            if (blocks.empty() || blocks.back() != token.delimiter) current.valid = false;
            else blocks.pop_back();
        }
    }
}
static bool declaration_name(const std::string& source, const declaration_span& span, std::string& name) {
    css_variable_lexer lexer(source.data(), span.colon, span.begin);
    css_variable_token token;
    do { token = lexer.next(); }
    while (token.kind == css_variable_token_kind::whitespace || token.kind == css_variable_token_kind::comment);
    if (token.kind != css_variable_token_kind::ident) return false;
    const auto ident = token;
    do { token = lexer.next(); }
    while (token.kind == css_variable_token_kind::whitespace || token.kind == css_variable_token_kind::comment);
    if (token.kind != css_variable_token_kind::end) return false;
    css_variable_lexer decoder(source.data() + ident.begin, ident.end - ident.begin);
    return decoder.decode_identifier([](void* out, const char* bytes, size_t size) {
        static_cast<std::string*>(out)->append(bytes, size);
        return true;
    }, &name);
}

static bool is_calc_expression(const std::string& value) {
    const std::string trimmed = str_trim(value);
    return trimmed.size() >= 5 && str_iequals(trimmed.substr(0, 5), "calc(");
}

// ═══ Compile longhand ══════════════════════════════════════════════════

static bool try_compile_longhand(
    const std::string& name,
    const std::string& value,
    bool important,
    int32_t declaration_order,
    style_property_registry_s* registry,
    compiled_property_declaration_s& output,
    aether_style_diagnostic_fn diagnostics_callback,
    void* diagnostics_user_data)
{
    const auto* def = registry->try_get(name.c_str());
    if (!def) return false;

    std::string normalized = str_trim(value);
    // Decode only for CSS-wide classification. The registered display parser
    // consumes source tokens itself; feeding it decoded text would re-interpret
    // an escaped backslash (e.g. \5c 66lex) as a second CSS escape.
    std::string wide_keyword = normalized;
    if (name == "display") {
        std::string ident;
        if (css_single_identifier(value, ident)) wide_keyword = std::move(ident);
    }
    compiled_style_value_s compiled;
    if (name == "font-family" || name == "font-style" || name == "letter-spacing" ||
        name == "font-size" || name == "font-weight" || name == "line-height")
        compiled.typography_source = normalized;

    const auto css_wide = def->css_wide ? def->css_wide(wide_keyword) : property_css_wide_e::none;
    if (css_wide == property_css_wide_e::initial || str_iequals(wide_keyword, "initial") || str_iequals(wide_keyword, "revert")) {
        compiled.mode = compiled_value_mode::initial;
    } else if (css_wide == property_css_wide_e::inherit || str_iequals(wide_keyword, "inherit")) {
        compiled.mode = compiled_value_mode::inherit;
    } else if (css_wide == property_css_wide_e::unset || str_iequals(wide_keyword, "unset")) {
        compiled.mode = compiled_value_mode::unset;
    } else if (contains_variable(normalized)) {
        compiled.mode = compiled_value_mode::deferred;
        compiled.deferred_source = normalized;
    } else {
        std::string parsed;
        if (!def->parse(normalized.c_str(), parsed)) {
            if (diagnostics_callback) {
                const auto failure = def->parse_failure ? def->parse_failure(normalized.c_str()) : property_apply_result_s{};
                if (failure.diagnostic_code) {
                    diagnostics_callback(failure.diagnostic_code, def->name.c_str(), normalized.c_str(),
                        failure.diagnostic_message, diagnostics_user_data);
                } else if (is_calc_expression(normalized)) {
                    diagnostics_callback("AETHER-CSS-CALC", def->name.c_str(), normalized.c_str(),
                        "The calc() expression is syntactically or dimensionally invalid.", diagnostics_user_data);
                }
            }
            return false;
        }
        compiled.mode = compiled_value_mode::value;
        compiled.typed_value = parsed;
    }

    compiled_property_declaration_s decl;
    // This supported pair is one cascade slot, including deferred/CSS-wide modes.
    decl.property_id = def->name == "-webkit-backdrop-filter"
        ? registry->try_get("backdrop-filter")->id : def->id;
    decl.value = compiled;
    decl.important = important;
    decl.declaration_order = declaration_order;
    output = std::move(decl);
    return true;
}

// Expand and validate the entire declaration before publishing any sibling.
// This helper is shared with computed substitution; it never applies values.
bool style_source_compile_shorthand(
    const style_shorthand_definition_s& shorthand,
    const std::string& source,
    bool important,
    int32_t declaration_order,
    style_property_registry_s* registry,
    std::vector<compiled_property_declaration_s>& output,
    aether_style_diagnostic_fn diagnostics_callback,
    void* diagnostics_user_data)
{
    if (shorthand.target_ids.empty() ||
        shorthand.target_ids.size() != shorthand.target_names.size()) return false;
    style_shorthand_writer_s writer;
    if (!shorthand.expand(source.c_str(), writer) ||
        writer.items.size() != shorthand.target_ids.size()) return false;
    std::vector<compiled_property_declaration_s> staged;
    staged.reserve(writer.items.size());
    for (const auto& item : writer.items) {
        compiled_property_declaration_s compiled;
        if (!try_compile_longhand(item.name, item.value, important, declaration_order,
                                  registry, compiled, diagnostics_callback, diagnostics_user_data)) return false;
        bool expected = false;
        for (auto id : shorthand.target_ids) if (id == compiled.property_id) expected = true;
        if (!expected) return false;
        for (const auto& previous : staged)
            if (previous.property_id == compiled.property_id) return false;
        staged.push_back(std::move(compiled));
    }
    output.insert(output.end(), staged.begin(), staged.end());
    return true;
}

// Ciclo 09 (Cambio 1): replica local de la admision de box-shadow de
// superficie (admission.cpp), renombrada con prefijo b0_. Copia VERBATIM
// de css_ws/split_words/iequals/signed_length/shadow_component/
// shadow_value (admission.cpp:46-56, :64-77, :84-89, :95-128, :172-218,
// :223-234): la unica diferencia es el nombre. Sin includes nuevos
// (m9 de la validacion Rev 1): <string_view>/<cctype>/<limits> ya estan
// (:13/:14/:15); std::strtod/std::isfinite/std::fabs llegan por los
// headers incluidos (la TU ya los usa en el lambda `number`);
// aether_color_rgba_try_parse es visible via style_runtime_types.h ->
// <aether/aether.h> (declaracion en aether.h:223).
static bool b0_ws(char c) noexcept { return c==' ' || c=='\t' || c=='\r' || c=='\n'; }
static bool b0_css_ws(char c) noexcept { return b0_ws(c) || c=='\f'; }
static bool b0_split_words(std::string_view v,std::string_view* words,std::size_t max,std::size_t& count) {
    count=0;std::size_t i=0;
    while(i<v.size()) {
        while(i<v.size()&&b0_css_ws(v[i]))++i;
        if(i==v.size())break;
        if(count==max)return false;
        const std::size_t start=i;
        while(i<v.size()&&!b0_css_ws(v[i]))++i;
        words[count++]=v.substr(start,i-start);
    }
    return count>0;
}
static bool b0_iequals(std::string_view a,std::string_view b) {
    if(a.size()!=b.size())return false;
    for(std::size_t i=0;i<a.size();++i)
        if(char(std::tolower(static_cast<unsigned char>(a[i])))!=char(std::tolower(static_cast<unsigned char>(b[i]))))return false;
    return true;
}
static bool b0_signed_length(std::string_view v,double& out) {
    std::size_t i=0;
    if(i<v.size()&&(v[i]=='+'||v[i]=='-'))++i;
    const std::size_t digits_start=i;
    bool nonzero=false;
    while(i<v.size()&&v[i]>='0'&&v[i]<='9'){nonzero|=(v[i]!='0');++i;}
    bool has_digits=i!=digits_start;
    if(i<v.size()&&v[i]=='.'&&i+1<v.size()&&v[i+1]>='0'&&v[i+1]<='9') {
        ++i;
        while(i<v.size()&&v[i]>='0'&&v[i]<='9'){nonzero|=(v[i]!='0');++i;}
        has_digits=true;
    }
    if(!has_digits)return false;
    if(i<v.size()&&(v[i]=='e'||v[i]=='E')) {
        std::size_t e=i+1;
        if(e<v.size()&&(v[e]=='+'||v[e]=='-'))++e;
        if(e>=v.size()||v[e]<'0'||v[e]>'9')return false;
        while(e<v.size()&&v[e]>='0'&&v[e]<='9')++e;
        i=e;
    }
    const std::size_t number_end=i;
    bool px=false;
    if(number_end+2==v.size()&&b0_iequals(v.substr(number_end,2),"px"))px=true;
    else if(number_end!=v.size())return false;
    std::string num(v.substr(0,number_end));
    char* end=nullptr;
    const double value=std::strtod(num.c_str(),&end);
    if(end==nullptr||*end!='\0')return false;
    if(!std::isfinite(value))return false;
    if(value==0.0&&nonzero)return false;
    if(!px&&value!=0.0)return false;
    out=value;
    return true;
}
static bool b0_shadow_component(std::string_view v) {
    std::string_view w[6];std::size_t n=0;
    if(!b0_split_words(v,w,6,n))return false;
    bool has_color=false,lengths_closed=false;
    int length_count=0;
    for(std::size_t k=0;k<n;++k) {
        auto word=w[k];
        if(b0_iequals(word,"inset"))return false;
        if(b0_iequals(word,"currentcolor")) {
            if(has_color)return false;
            has_color=true;
            if(length_count)lengths_closed=true;
            continue;
        }
        {
            std::string token(word);
            aether_color_rgba c{};
            if(aether_color_rgba_try_parse(token.c_str(),&c)) {
                if(has_color)return false;
                has_color=true;
                if(length_count)lengths_closed=true;
                continue;
            }
        }
        if(lengths_closed)return false;
        double value=0;
        if(!b0_signed_length(word,value))return false;
        if(length_count==4)return false;
        if(length_count==0||length_count==1) {
            if(std::fabs(value)>8192)return false;
        } else if(length_count==2) {
            if(value<0)return false;
            if(value!=0&&value<1)return false;
            if(value>64)return false;
        } else {
            if(std::fabs(value)>8192)return false;
        }
        ++length_count;
    }
    return length_count>=2;
}
static bool b0_shadow_value(std::string_view v) {
    if(b0_iequals(v,"none"))return true;
    std::size_t i=0;
    for(;;) {
        const std::size_t comma=v.find(',',i);
        const std::string_view component=comma==std::string_view::npos?v.substr(i):v.substr(i,comma-i);
        if(!b0_shadow_component(component))return false;
        if(comma==std::string_view::npos)break;
        i=comma+1;
    }
    return true;
}
static bool b0_text_shadow_component(std::string_view v) {
    std::string_view w[6];std::size_t n=0;
    if(!b0_split_words(v,w,6,n))return false;
    bool has_color=false,lengths_closed=false;
    int length_count=0;
    for(std::size_t k=0;k<n;++k) {
        auto word=w[k];
        if(b0_iequals(word,"inset"))return false;
        if(b0_iequals(word,"currentcolor")) {
            if(has_color)return false;
            has_color=true;
            if(length_count)lengths_closed=true;
            continue;
        }
        {
            std::string token(word);
            aether_color_rgba c{};
            if(aether_color_rgba_try_parse(token.c_str(),&c)) {
                if(has_color)return false;
                has_color=true;
                if(length_count)lengths_closed=true;
                continue;
            }
        }
        if(lengths_closed)return false;
        double value=0;
        if(!b0_signed_length(word,value))return false;
        if(length_count==3)return false;
        if(length_count==0||length_count==1) {
            if(std::fabs(value)>8192)return false;
        } else {
            if(value!=0)return false;
        }
        ++length_count;
    }
    return length_count>=2;
}
static bool b0_text_shadow_value(std::string_view v) {
    if(b0_iequals(v,"none"))return true;
    std::size_t i=0;
    for(;;) {
        const std::size_t comma=v.find(',',i);
        const std::string_view component=comma==std::string_view::npos?v.substr(i):v.substr(i,comma-i);
        if(!b0_text_shadow_component(component))return false;
        if(comma==std::string_view::npos)break;
        i=comma+1;
    }
    return true;
}
// Ciclo 06 (Cambio 1): ¿empieza el valor por "linear-gradient("?
// Réplica exacta del bucle insensible a mayúsculas de la superficie
// (admission.cpp:73-79); starts_gradient no es reutilizable (namespace
// anónimo de esa TU). El fallback rfind es sensible a mayúsculas y queda
// prohibido: un LINEAR-GRADIENT(...) divergiría entre B0 y superficie.
static bool b0_starts_gradient(const std::string& value) noexcept {
    constexpr std::string_view prefix="linear-gradient(";
    if(value.size()<prefix.size())return false;
    for(std::size_t i=0;i<prefix.size();++i)
        if(char(std::tolower(static_cast<unsigned char>(value[i])))!=prefix[i])return false;
    return true;
}
// Ciclo 10 (Cambio 1): réplicas de trim/alpha (admission.cpp:35, :32)
// para la réplica de transform_value/transform_component. La TU ya
// tiene b0_ws (:332), b0_css_ws (:333), b0_iequals (:346-351) y
// b0_signed_length (:352-385): NO se duplican.
static std::string_view b0_trim(std::string_view s) {while(!s.empty()&&b0_css_ws(s.front()))s.remove_prefix(1);while(!s.empty()&&b0_css_ws(s.back()))s.remove_suffix(1);return s;}
static bool b0_alpha(char c) noexcept { return (c>='a'&&c<='z') || (c>='A'&&c<='Z'); }
// Ciclo 10 (Cambio 1): una función de traslación, réplica token a token
// de transform_component (admission.cpp:241-267). Espejo de
// parse_transform_function (transforms.cpp:146-168). El nombre va pegado
// al '(' (sin espacio: el runtime tokeniza `translate (` como ident, no
// como función); los argumentos se separan por ',' y se recortan; cada
// longitud es b0_signed_length con |v| <= 65536 (bounded_offset del
// kernel, render_kernel.h:136). translateZ solo admite el cero
// (identidad).
static bool b0_transform_component(std::string_view v,bool& is_translate_z) {
    is_translate_z=false;
    const std::size_t open=v.find('(');
    if(open==std::string_view::npos||open==0||v.back()!=')')return false;
    for(std::size_t k=0;k<open;++k)if(!b0_alpha(v[k]))return false;
    const std::string_view name=v.substr(0,open);
    const bool is_z=b0_iequals(name,"translatez");
    is_translate_z=is_z;
    if(!is_z&&!b0_iequals(name,"translate")&&!b0_iequals(name,"translatex")&&!b0_iequals(name,"translatey"))return false;
    const std::string_view inner=v.substr(open+1,v.size()-open-2);
    std::size_t argc=0;
    std::size_t i=0;
    for(;;) {
        const std::size_t comma=inner.find(',',i);
        const std::string_view arg=b0_trim(comma==std::string_view::npos?inner.substr(i):inner.substr(i,comma-i));
        double value=0;
        if(!b0_signed_length(arg,value))return false;
        if(std::fabs(value)>65536)return false;
        if(is_z&&value!=0.0)return false;
        ++argc;
        if(comma==std::string_view::npos)break;
        i=comma+1;
    }
    if(is_z)return argc==1;
    if(b0_iequals(name,"translatex")||b0_iequals(name,"translatey"))return argc==1;
    return argc>=1&&argc<=2;
}
// Ciclo 10 (Cambio 1): lista de traslaciones, réplica token a token de
// transform_value (admission.cpp:272-287). "none" solo, o 1+ funciones;
// un '(' dentro de un argumento hace fallar b0_signed_length (p. ej.
// calc(...)), así que las funciones anidadas se rechazan sin contar
// paréntesis.
static bool b0_transform_value(std::string_view v) {
    if(b0_iequals(v,"none"))return true;
    std::size_t i=0;
    for(;;) {
        while(i<v.size()&&b0_css_ws(v[i]))++i;
        if(i>=v.size())return false;
        const std::size_t close=v.find(')',i);
        if(close==std::string_view::npos)return false;
        bool is_z=false;
        if(!b0_transform_component(v.substr(i,close-i+1),is_z))return false;
        i=close+1;
        while(i<v.size()&&b0_css_ws(v[i]))++i;
        if(i>=v.size())return true;
        if(!b0_alpha(v[i]))return false;
    }
}
// Ciclo 14 (Cambio 3): overflow en B0. Espejo de la rama de admision de
// superficie (admission.cpp, Cambio 1): longhands 1 palabra, shorthand
// 1-2 palabras, keywords visible|hidden|auto|scroll|clip (b0_iequals,
// insensible a mayusculas, como box-shadow/text-shadow/transform).
// `inherit` y globales se rechazan (los gates pinnean computados).
// Va ANTES del bucle de un solo token (junto a box-shadow/text-shadow/
// transform, :602-627): el shorthand de 2 valores es multi-token y el
// bucle ya habria devuelto `false` (misma trampa que text-shadow,
// ciclo 13 Cambio 3).
static bool b0_overflow_value(std::string_view v,bool shorthand) {
    std::size_t i=0,n=0;
    for(;;) {
        while(i<v.size()&&b0_css_ws(v[i]))++i;
        if(i>=v.size())return n>0&&(!shorthand||n<=2);
        const std::size_t start=i;
        while(i<v.size()&&!b0_css_ws(v[i]))++i;
        const std::string_view word=v.substr(start,i-start);
        if(!b0_iequals(word,"visible")&&!b0_iequals(word,"hidden")&&!b0_iequals(word,"auto")&&!b0_iequals(word,"scroll")&&!b0_iequals(word,"clip"))return false;
        ++n;
        if(!shorthand&&n>1)return false;
        if(shorthand&&n>2)return false;
    }
}
// B0 capability evidence uses the compiler's decoded declaration name and
// component lexer. It never extracts CSS or reconstructs selector syntax.
// This is deliberately stricter than general CSS acceptance.
static bool b0_declaration_supported(const std::string& name,const std::string& value) {
    // background-image: un solo url(...). El url('...') entrecomillado lexa
    // como varios tokens (función + string + cierre), así que el bucle
    // genérico de un token lo rechazaría; decode_url acepta ambas formas y
    // exige que todo el valor sea la url (url(a), url(b) falla → CSS_LOSS).
    // Sin data-URLs en el ciclo 01 (§6).
    if(name=="background-image") {
        // Ciclo 06 (Cambio 1): gradiente lineal g1. Al inicio del bloque,
        // ANTES de decode_url: la misma función que fija la evidencia del
        // builder (builtin_properties.cpp:1383-1384), así nada admitido
        // puede fallar la evidencia y terminar en INTERNAL (trampa M1 del
        // ciclo 03). No hay caso `none` en B0: `background-image:none` hoy
        // falla en decode_url -> CSS_LOSS (preexistente, fuera de alcance);
        // esta rama no debe añadir un caso `none` ni tocar el camino url().
        if(b0_starts_gradient(value)) return aether_linear_gradient_g1_source_supported(value.c_str());
        css_variable_lexer lexer(value.data(),value.size());
        std::string source;
        if(!lexer.decode_url(source)) return false;
        if(source.empty()) return false;
        if(source.size()>=5) {
            std::string head=source.substr(0,5);
            for(auto& c:head) c=char(std::tolower(static_cast<unsigned char>(c)));
            if(head=="data:") return false;
        }
        return true;
    }
    // Ciclo 09 (Cambio 1): box-shadow en B0. Replica local de
    // shadow_value/shadow_component/signed_length (admission.cpp:172-234,
    // :95-128): px-only, topes del kernel (render_kernel.h:374-377),
    // rechazo de `inset`, `none` admitido, sombras multiples admitidas.
    // La puerta es px-only como la admision de superficie: el runtime
    // (shadow_list_parse, shadow_values.cpp:69-73) admite em/rem y los
    // resuelve con font 16, pero el aplicado usa el font real (trampa
    // em/rem del ciclo 04, §2.4); admitir em aqui divergiria.
    // Va ANTES del bucle de un solo token (junto a background-image):
    // una rama junto a `opacity` (:533) seria inalcanzable para valores
    // multi-token (el bucle ya devolvio `false`).
    if(name=="box-shadow")return b0_shadow_value(value);
    // Ciclo 13 (Cambio 3): text-shadow en B0. Replica local de
    // text_shadow_value/text_shadow_component (admission.cpp): px-only,
    // blur == 0, maximo 3 longitudes (sin spread), `inset` rechazado,
    // `none` admitido, sombras multiples admitidas. La puerta es px-only
    // como la admision de superficie: el runtime (shadow_list_parse,
    // shadow_values.cpp:69-73) admite em/rem y los resuelve con font 16,
    // pero el aplicado usa el font real (trampa em/rem del ciclo 04,
    // §2.4); admitir em aqui divergiria. Va ANTES del bucle de un solo
    // token (junto a box-shadow): una rama junto a `opacity` seria
    // inalcanzable para valores multi-token (el bucle ya devolvio `false`).
    if(name=="text-shadow")return b0_text_shadow_value(value);
    // Ciclo 10 (Cambio 1): transform en B0. Réplica local de
    // transform_value/transform_component (admission.cpp:272-287,
    // :241-267): px-only, topes del kernel (bounded_offset,
    // render_kernel.h:136), `none` admitido, translateX/Y/Z admitidos
    // (Z solo cero), escala / rotación / skew / matrix rechazados. La
    // puerta es px-only como la admisión de superficie: el runtime
    // (parse_length, transforms.cpp:120-137) admite em/rem/% y los
    // resuelve con el font y la caja, pero el aplicado usa el font real
    // y la caja real (trampa em/rem del ciclo 04, §2.4); admitir em
    // aquí divergiría. Va ANTES del bucle de un solo token (junto a
    // background-image y box-shadow): una rama junto a `opacity`
    // (:533) seria inalcanzable para valores multi-token (el bucle ya
    // devolvio `false`).
    if(name=="transform")return b0_transform_value(value);
    if(name=="overflow")return b0_overflow_value(value,true);
    if(name=="overflow-x"||name=="overflow-y")return b0_overflow_value(value,false);
    // P0-01a (Cambio 5(c), D-CALC-B0): calc() en width/height. Va ANTES
    // del bucle de un solo token (junto a box-shadow/transform): una rama
    // junto a `opacity` seria inalcanzable para valores multi-token (el
    // bucle ya devolvio `false`). SOLO width/height: para cualquier otro
    // nombre, calc sigue al bucle -> false -> (-10,3,4). Se acepta solo
    // si try_parse da longitud con linear_percent == 0 (el % rechaza en
    // la puerta 1, no en la 2: el computado con % no pasaria length()).
    if((name=="width"||name=="height")&&is_calc_expression(value)) {
        aether_css_length l{};
        if(aether_css_length_try_parse(value.c_str(),&l)==AETHER_FALSE)return false;
        return l.linear_percent==0;
    }
    css_component_lexer lexer(value.data(),value.size());
    css_variable_token first; bool found=false;
    for(;;){auto t=lexer.next();if(t.kind==css_variable_token_kind::end)break;
        if(t.kind==css_variable_token_kind::whitespace || t.kind==css_variable_token_kind::comment)continue;
        if(found)return false;
        first=t;found=true;
    }
    if(!found)return false;
    const std::string token=value.substr(first.begin,first.end-first.begin);
    auto word=[&](const char* expected){std::string decoded;return
        css_single_identifier(token,decoded)&&decoded==expected;};
    auto number=[&](double low,double high,bool pixels,bool integral){
        using S=css_variable_serialization;
        if(first.serialization!=S::number && first.serialization!=S::dimension)return false;
        const auto numeric=token.substr(0,first.numeric_end-first.begin);
        char* end=nullptr;const double n=std::strtod(numeric.c_str(),&end);
        if(!end || *end || !std::isfinite(n) || n<low || n>high || (integral && std::floor(n)!=n))return false;
        if(first.serialization==S::dimension){std::string unit;return pixels &&
            css_single_identifier(token.substr(first.numeric_end-first.begin),unit)&&unit=="px";}
        return !pixels || n==0;
    };
    auto percent=[&](double low,double high,bool integral){
        using S=css_variable_serialization;
        if(first.serialization!=S::percentage)return false;
        const auto numeric=token.substr(0,first.numeric_end-first.begin);
        char* end=nullptr;const double n=std::strtod(numeric.c_str(),&end);
        return end&&!*end&&std::isfinite(n)&&n>=low&&n<=high&&(!integral||std::floor(n)==n);
    };
    auto color=[&](){if(first.serialization!=css_variable_serialization::hash ||
        (token.size()!=4 && token.size()!=7))return false;
        return std::all_of(token.begin()+1,token.end(),[](unsigned char c){return std::isxdigit(c)!=0;});};
    // Ciclo 21 (Cambio 3(a)): admitir la forma rem/em para las
    // propiedades de la rebanada. Dimension unica cuya unidad (via
    // css_single_identifier, insensible a mayusculas) sea "rem" o "em"
    // y cuyo coeficiente (strtod sobre la parte numerica del token,
    // igual que number()) sea finito y >= 0. Sin tope superior en el
    // coeficiente (la puerta 2 impone los rangos sobre el resuelto) y
    // sin exigencia de entero en el coeficiente (el entero se exige
    // sobre el resuelto fisico, puerta 2). Paridad de exponentes (n11):
    // el prefijo numerico debe casar con la gramatica del Cambio 1(a)
    // (^\d*\.?\d+$); si contiene 'e'/'E' (p. ej. 1e1rem, coeficiente 10
    // por strtod), rem_em() rechaza, igual que el helper de superficie
    // — sin esta regla B0 admitiria 1e1rem y la superficie no. La forma
    // que falla (negativo, NaN, no-dimension, otra unidad, exponente)
    // -> puerta 1 rechaza -> (-10,3,4) CSS_LOSS.
    auto rem_em=[&](){
        using S=css_variable_serialization;
        if(first.serialization!=S::dimension)return false;
        const auto numeric=token.substr(0,first.numeric_end-first.begin);
        bool digits=false,dot=false,dot_digits=false;
        for(char c:numeric){
            if(c>='0'&&c<='9'){digits=true;if(dot)dot_digits=true;continue;}
            if(c=='.'&&!dot){dot=true;continue;}
            return false;
        }
        if(!digits||(dot&&!dot_digits))return false;
        char* end=nullptr;const double n=std::strtod(numeric.c_str(),&end);
        if(!end || *end || !std::isfinite(n) || n<0)return false;
        std::string unit;
        return css_single_identifier(token.substr(first.numeric_end-first.begin),unit)&&(unit=="rem"||unit=="em");
    };
    // P0-01a (Cambio 5(a)): espejo de rem_em() para las unidades de
    // viewport (vw/vh/dvh/svh/lvh). Dimension unica cuya unidad (via
    // css_single_identifier, insensible a mayusculas) sea una de ellas,
    // con coeficiente por la misma gramatica que rem_em()
    // (^\d*\.?\d+$, sin exponente, finito y >= 0). Sin tope superior en
    // el coeficiente (la puerta 2 impone los rangos sobre el resuelto);
    // `1e1dvh` rechaza en la puerta 1, como `1e1rem`.
    auto viewport_unit=[&](){
        using S=css_variable_serialization;
        if(first.serialization!=S::dimension)return false;
        const auto numeric=token.substr(0,first.numeric_end-first.begin);
        bool digits=false,dot=false,dot_digits=false;
        for(char c:numeric){
            if(c>='0'&&c<='9'){digits=true;if(dot)dot_digits=true;continue;}
            if(c=='.'&&!dot){dot=true;continue;}
            return false;
        }
        if(!digits||(dot&&!dot_digits))return false;
        char* end=nullptr;const double n=std::strtod(numeric.c_str(),&end);
        if(!end || *end || !std::isfinite(n) || n<0)return false;
        std::string unit;
        return css_single_identifier(token.substr(first.numeric_end-first.begin),unit)&&(unit=="vw"||unit=="vh"||unit=="dvh"||unit=="svh"||unit=="lvh");
    };
    if(name=="display")return word("block")||word("inline");
    if(name=="position")return word("static");
    if(name=="box-sizing")return word("content-box");
    if(name=="font-family")return word("aetherb0");
    if(name=="font-size")return number(8,48,true,true)||rem_em();
    if(name=="line-height")return number(8,96,true,true)||rem_em();
    if(name=="font-weight")return number(400,400,false,true)||number(700,700,false,true);
    if(name=="font-style")return word("normal")||word("italic")||word("oblique"); /* Ciclo 23 (Cambio 6(a)). */
    if(name=="text-transform")return word("none")||word("uppercase")||word("lowercase")||word("capitalize"); /* Ciclo 25 (Cambio 2). */
    if(name=="white-space")return word("nowrap")||word("normal");
    if(name=="direction")return word("ltr");
    if(name=="text-align")return word("start")||word("center");
    if(name=="opacity")return number(-std::numeric_limits<double>::max(),std::numeric_limits<double>::max(),false,false)||percent(-std::numeric_limits<double>::max(),std::numeric_limits<double>::max(),false);
    if(name=="height")return word("auto")||number(0,8192,true,false)||rem_em()||viewport_unit(); // Ciclo 12: altura px solo para <img> (verify_style la exige por tag); la puerta 8 de B0 se mueve de -10/3/4 a -10/4/3 (documentado §1 Q2).
    if(name=="width")return word("auto")||number(0,8192,true,false)||rem_em()||viewport_unit();
    if(name=="color" || name=="border-color")return color();
    if(name=="background-color")return color()||word("transparent");
    if(name=="background-repeat")return word("repeat")||word("no-repeat")||word("repeat-x")||word("repeat-y")||word("space")||word("round");
    if(name=="background-position")return word("left")||word("center")||word("right")||word("top")||word("bottom")||number(0,8192,true,false)||percent(0,100,false);
    if(name=="background-size")return word("auto")||word("cover")||word("contain")||number(0,8192,true,false)||percent(0,8192,false);
    if(name=="border-radius")return number(0,32,true,true);
    if(name=="border-style")return word("solid");
    if(name=="border-width" || name=="margin-top" || name=="margin-right" ||
       name=="margin-bottom" || name=="margin-left" || name=="padding-top" ||
       name=="padding-right" || name=="padding-bottom" || name=="padding-left")
        return number(0,8192,true,false)||rem_em();
    return false;
}
static bool b0_selector_supported(const compiled_selector_s& selector) {
    if(selector.steps.empty() || selector.pseudo_element!=aether_pseudo_element_t::none)return false;
    for(const auto& step:selector.steps){const auto& c=step.compound;
        if((step.relation_to_next!=COMB_NONE && step.relation_to_next!=COMB_DESCENDANT) ||
            !c.attributes.empty() || !c.pseudos.empty() ||
            (c.type_name.empty() && c.ids.empty() && c.classes.empty()) || c.type_name=="*")return false;
    }
    return true;
}

// ═══ Compile declarations ══════════════════════════════════════════════

static declaration_compilation_result compile_declarations(
    const std::string& source,
    const std::string& original,
    style_property_registry_s* registry,
    aether_style_diagnostic_fn diagnostics_callback,
    void* diagnostics_user_data, style_source_accounting_s& accounting,
    style_source_budget_s& budget, style_source_work_s* work)
{
    declaration_compilation_result result;
    int32_t declaration_order = 0;

    for (const auto& segment : declaration_spans(source, budget, work)) {
        // Empty/comment-only segments carry no discarded declaration.
        bool nonempty = false;
        for (size_t i = segment.begin; i < segment.end; ++i)
            if (!std::isspace(static_cast<unsigned char>(source[i]))) { nonempty = true; break; }
        if (!nonempty) continue;
        accounting.add(accounting.declarations, 1, accounting.max_declarations);
        if (!segment.valid || segment.colon == std::string::npos) { accounting.loss(style_source_loss::malformed_declaration); continue; }
        std::string name;
        if (!declaration_name(source, segment, name)) { accounting.loss(style_source_loss::malformed_declaration); continue; }
        std::string value = source.substr(segment.colon + 1, segment.end - segment.colon - 1);
        const bool important = css_strip_important(value);
        accounting.b0_subset = accounting.b0_subset && b0_declaration_supported(str_to_lower(name),value);
        if (name.empty()) { accounting.loss(style_source_loss::malformed_declaration); continue; }
        // Empty custom properties are valid and must not trigger var() fallback.

        if (name.size() > 2 && name[0] == '-' && name[1] == '-') {
            custom_property_declaration_s custom;
            custom.name = name;
            custom.source = value;
            std::string original_value = original.substr(segment.colon + 1, segment.end - segment.colon - 1);
            css_strip_important(original_value);
            if (original_value != value) custom.original_source = std::move(original_value);
            custom.important = important;
            custom.declaration_order = declaration_order++;
            result.custom.push_back(custom);
            continue;
        }

        if (value.empty()) { accounting.loss(style_source_loss::rejected_declaration); continue; }
        name = str_to_lower(name);
        if (name == "font" || name == "all" || name == "font-stretch" ||
            name == "font-feature-settings" || name == "font-variation-settings" ||
            name == "word-spacing" || name == "unicode-bidi") result.typography_discarded = true;
        if (name == "backdrop-filter" || name == "-webkit-backdrop-filter") {
            value = original.substr(segment.colon + 1, segment.end - segment.colon - 1);
            css_strip_important(value);
        }
        if (name == "content") {
            compiled_content_declaration_s content;
            content.source = value;
            content.important = important;
            content.declaration_order = declaration_order++;
            result.content.push_back(std::move(content));
            continue;
        }

        const auto* shorthand = registry->try_get_shorthand(name.c_str());
        if (shorthand) {
            const int32_t order = declaration_order++;
            if (contains_variable(value)) {
                // Syntax is checked before cascade participation, without resolving
                // variables or testing the eventual property-specific grammar.
                if (validate_pending_declaration_value(value) && !shorthand->target_ids.empty())
                    result.shorthands.push_back({name, value, important, order});
                else accounting.loss(style_source_loss::rejected_declaration);
                continue;
            }
            if (!style_source_compile_shorthand(*shorthand, value, important, order, registry,
                result.properties, diagnostics_callback, diagnostics_user_data)) accounting.loss(style_source_loss::rejected_declaration);
            continue;
        }

        if (!registry->try_get(name.c_str())) {
            accounting.loss(style_source_loss::unknown_declaration);
            continue;
        }

        compiled_property_declaration_s compiled;
        if (try_compile_longhand(name, value, important, declaration_order++, registry, compiled,
                                 diagnostics_callback, diagnostics_user_data))
            result.properties.push_back(std::move(compiled));
        else {
          if (name == "width" && !contains_variable(value)) accounting.reject_direct_width();
          else accounting.loss(style_source_loss::rejected_declaration);
          if (name == "font-family" || name == "font-style" || name == "letter-spacing" ||
        name == "font-size" || name == "font-weight" || name == "line-height")
            result.typography_discarded = true;
        }
    }

    return result;
}

namespace {
struct supports_parser_s {
    const std::string& source;
    style_property_registry_s* registry;
    std::vector<css_variable_token> tokens;
    std::vector<size_t> mate;
    bool valid=true, exhausted=false;
    struct result { bool syntax=false, truth=false, covered=false; };
    supports_parser_s(const std::string& s, size_t& budget):source(s),registry(style_property_registry_get_global()) {
        css_component_lexer lexer(s.data(),s.size());
        std::vector<size_t> stack;
        for(;;){
            auto t=lexer.next();
            if(t.kind==css_variable_token_kind::end)break;
            if(!budget){exhausted=true;valid=false;return;} --budget;
            if(t.kind==css_variable_token_kind::error){valid=false;return;}
            if(t.kind==css_variable_token_kind::whitespace||t.kind==css_variable_token_kind::comment)continue;
            const size_t n=tokens.size(); tokens.push_back(t);mate.push_back(n);
            if(t.kind==css_variable_token_kind::open||t.kind==css_variable_token_kind::function){
                if(stack.size()>=32){valid=false;return;}stack.push_back(n);
            }else if(t.kind==css_variable_token_kind::close){
                if(stack.empty()){valid=false;return;}auto j=stack.back();stack.pop_back();
                const char c=tokens[j].delimiter;
                if(t.delimiter!=(c=='('?')':c=='['?']':'}')){valid=false;return;}
                mate[j]=n;mate[n]=j;
            }
        }
        if(!stack.empty())valid=false;
    }
    bool word(size_t p,const char* expected)const {
        if(p>=tokens.size()||tokens[p].kind!=css_variable_token_kind::ident)return false;
        std::string id;return css_single_identifier(source.substr(tokens[p].begin,tokens[p].end-tokens[p].begin),id)&&id==expected;
    }
    result declaration(size_t a,size_t b) {
        // Only one name : complete-value. No semicolon, braces or annotation
        // remnants may be ignored by the tolerant declaration-list compiler.
        if(a+2>b||tokens[a].kind!=css_variable_token_kind::ident||tokens[a+1].delimiter!=':')return {};
        if(a+2==b)return {true,false,false};
        for(size_t i=a+2;i<b;++i){
            if(tokens[i].delimiter==';'||tokens[i].delimiter=='{'||tokens[i].delimiter=='}')return {};
        }
        std::string name;
        if(!css_single_identifier(source.substr(tokens[a].begin,tokens[a].end-tokens[a].begin),name))return {};
        std::string value=source.substr(tokens[a+2].begin,tokens[b-1].end-tokens[a+2].begin);
        const bool important=css_strip_important(value);
        // A terminal annotation was stripped above; any remaining ! is invalid.
        css_component_lexer vl(value.data(),value.size());
        for(;;){auto t=vl.next();if(t.kind==css_variable_token_kind::end)break;if(t.delimiter=='!')return {true,false,false};}
        std::string id;const bool single=css_single_identifier(value,id);
        bool covered=name=="display"&&single&&(id=="none"||id=="block"||id=="inline"||id=="inline-block"||id=="flex"||id=="table"||id=="table-row"||id=="table-cell"||id=="initial"||id=="inherit"||id=="unset");
        if(!registry)return {true,false,false};
        compiled_property_declaration_s discarded;
        // No mutation, style application, diagnostic callbacks or external order.
        bool accepted=(!contains_variable(value)||validate_pending_declaration_value(value)) &&
            try_compile_longhand(name,value,important,0,registry,discarded,nullptr,nullptr);
        if(!accepted){
            if(const auto* sh=registry->try_get_shorthand(name.c_str())){
                std::vector<compiled_property_declaration_s> tmp;
                accepted=style_source_compile_shorthand(*sh,value,important,0,registry,tmp,nullptr,nullptr);
            }
        }
        return {true,accepted,covered};
    }
    result atom(size_t& p,size_t end,size_t depth) {
        if(p>=end||depth>32)return {};
        auto t=tokens[p];const size_t close=mate[p];
        if(t.kind==css_variable_token_kind::function){
            if(close<=p||close>=end)return {};
            p=close+1;return {true,false,false};
        }
        if(t.kind!=css_variable_token_kind::open||t.delimiter!='('||close<=p||close>=end)return {};
        const size_t a=p+1,b=close;p=close+1;
        if(a==b)return {true,false,false};
        if(a+1<b&&tokens[a].kind==css_variable_token_kind::ident&&tokens[a+1].delimiter==':'){auto r=declaration(a,b);return r.syntax?r:result{true,false,false};}
        // A condition starts with not or supports-in-parens. Anything else
        // starting with an identifier is general-enclosed, CSS false.
        if(tokens[a].kind==css_variable_token_kind::ident&&!word(a,"not"))return {true,false,false};
        auto nested=condition(a,b,depth+1);
        return nested.syntax?nested:result{true,false,false};
    }
    result condition(size_t a,size_t b,size_t depth=0) {
        if(depth>32||a==b)return {};
        size_t p=a;
        if(word(p,"not")){++p;auto r=atom(p,b,depth);if(!r.syntax||p!=b)return {};r.truth=!r.truth;return r;}
        auto r=atom(p,b,depth);if(!r.syntax)return {};
        int op=0;
        while(p<b){
            int next=word(p,"and")?1:word(p,"or")?2:0;
            if(!next||(op&&next!=op))return {};
            op=next;++p;
            auto rhs=atom(p,b,depth);if(!rhs.syntax)return {};
            r.covered=r.covered&&rhs.covered; // audit before boolean folding
            r.truth=op==1?(r.truth&&rhs.truth):(r.truth||rhs.truth);
        }
        return r;
    }
};
}
supports_condition_evidence_s supports_condition_probe(const std::string& source,size_t& budget) {
    supports_parser_s parser(source,budget);
    supports_condition_evidence_s e;e.budget_exhausted=parser.exhausted;
    if(!parser.valid||source.find('\0')!=std::string::npos)return e;
    auto r=parser.condition(0,parser.tokens.size());
    e.syntax_valid=r.syntax;e.matches=r.syntax&&r.truth;e.profile_supported=r.syntax&&r.covered;
    e.consumed=source.size();return e;
}

// ═══ Compile ranges (iterative depth-first source order) ════════════════

static aether_status_t source_limit_error(aether_style_diagnostic_fn callback, void* user_data,
                                         const char* reason) {
    if (callback) callback("AETHER-CSS-LIMIT", "", "", reason, user_data);
    return AETHER_ERROR_INVALID_STATE;
}

static aether_status_t compile_range(
    const std::string& source,
    const std::string& original,
    int32_t start,
    int32_t end,
    media_condition_s* inherited_condition,
    int64_t sheet_handle,
    style_sheet_layer layer,
    style_property_registry_s* registry,
    int32_t& rule_id_counter,
    std::vector<compiled_rule_s>& out_rules,
    aether_style_diagnostic_fn diagnostics_callback,
    void* diagnostics_user_data,
    media_condition_allocation_scope_s& media_scope, style_source_accounting_s& accounting,
    style_source_budget_s& budget, style_source_work_s* work)
{
    struct frame_s {
        int32_t index;
        int32_t end;
        media_condition_s* condition;
        bool active;
    };
    style_source_block_index_s blocks(source);
    if(blocks.recovered())accounting.incomplete(style_source_loss::incomplete_parse);
    std::vector<frame_s> frames{{start, end, inherited_condition, true}};
    size_t supports_budget=65536;
    size_t keyframes_budget=65536;
    while (!frames.empty()) {
        auto& frame = frames.back();
        auto& index = frame.index;
        const auto end = frame.end;
        skip_whitespace(source, index, end);
        if (index >= end) {
            frames.pop_back();
            continue;
        }

        source_charge(budget.rules, 1, budget.rules_limit);
        accounting.add(accounting.rules, 1, accounting.max_rules);
        if (work) source_work_add(work->work_rule_starts, 1);
        if (source[index] == '@') {
            accounting.loss(style_source_loss::at_rule);
            accounting.b0_subset=false;
            int32_t at_offset = index;
            index++;
            css_component_lexer at_lexer(original.data(),static_cast<size_t>(end),static_cast<size_t>(index));
            const auto name_token=at_lexer.next();
            if(name_token.kind!=css_variable_token_kind::ident && name_token.kind!=css_variable_token_kind::function){accounting.incomplete(style_source_loss::incomplete_parse);index=end;continue;}
            // @media(...) has no whitespace between its at-keyword and prelude.
            // The component lexer groups the following '(' with the name; keep
            // that punctuation in the prelude rather than dropping the rule.
            const size_t name_end=name_token.end-(name_token.kind==css_variable_token_kind::function?1:0);
            std::string name;
            if(!css_single_identifier(original.substr(name_token.begin,name_end-name_token.begin),name)){accounting.incomplete(style_source_loss::incomplete_parse);index=end;continue;}
            index=static_cast<int32_t>(name_end);
            skip_whitespace(source, index, end);

            int32_t delimiter = find_at_rule_delimiter(source, index, end);
            if (delimiter < 0) {
                accounting.incomplete(style_source_loss::incomplete_parse);
                index = end;
                continue;
            }

            if (str_iequals(name, "import") || str_iequals(name, "font-face")) { accounting.external_pending = true; accounting.incomplete(style_source_loss::external_source); }
            if (name == "media" || name == "supports") accounting.loss(style_source_loss::conditional_source);
            if (source[delimiter] == ';') {
                index = delimiter + 1;
                continue;
            }

            const auto* extent = blocks.find(delimiter);
            if (!extent || extent->next > end) return AETHER_ERROR_INVALID_STATE;
            std::string prelude = str_trim(source.substr(index, delimiter - index));
            const std::string supports_prelude=original.substr(index,delimiter-index);

            // Commit the parent's source position before push_back can move
            // frames. The block-index cursor still belongs to the child next.
            index = extent->next;
            if ((name == "media" || name == "supports") && frames.size() > 32)
                return source_limit_error(diagnostics_callback, diagnostics_user_data, "Conditional nesting exceeds 32.");
            if (name == "supports") {
                const auto evidence=supports_condition_probe(supports_prelude, supports_budget);
                if(evidence.budget_exhausted)return source_limit_error(diagnostics_callback,diagnostics_user_data,"Supports token budget exhausted.");
                frames.push_back({delimiter+1,extent->body_end,frame.condition,frame.active&&evidence.syntax_valid&&evidence.matches});
            } else if (name == "keyframes") {
                auto keyframes=std::make_shared<paused_keyframes_s>(paused_keyframes_parse(
                    supports_prelude,original.substr(delimiter+1,extent->body_end-delimiter-1), &keyframes_budget));
                if(keyframes->limit_exceeded)return source_limit_error(diagnostics_callback,diagnostics_user_data,"Keyframes limit exceeded.");
                if(frame.active && !keyframes->name.empty()) {
                    if(!style_rule_ids_fit(rule_id_counter,1))return source_limit_error(diagnostics_callback,diagnostics_user_data,"Keyframes rule ID exhausted.");
                    charge_expansion({},1,true,budget,accounting);
                    compiled_rule_s rule;rule.rule_id=rule_id_counter++;rule.source_order=rule.rule_id;
                    rule.sheet_handle=sheet_handle;rule.layer=layer;rule.condition=frame.condition;
                    rule.keyframes=std::move(keyframes);out_rules.push_back(std::move(rule));
                }
            } else if (name == "media") {
                media_condition_s* media = media_condition_parse(
                    prelude.c_str(), nullptr, nullptr, at_offset, &media_scope);
                media_condition_s* combined = media_condition_and(frame.condition, media, &media_scope);
                frames.push_back({delimiter + 1, extent->body_end, combined, frame.active});
            }
            continue;
        }

        int32_t opening = find_open_brace(source, index, end);
        if (opening < 0) {
            accounting.incomplete(style_source_loss::incomplete_parse);
            frames.pop_back();
            continue;
        }
        const auto* extent = blocks.find(opening);
        if (!extent || extent->next > end) return AETHER_ERROR_INVALID_STATE;

        // Trailing whitespace can belong to a CSS escape in the final name.
        std::string selector_text = original.substr(index, opening - index);
        std::string declaration_text =
            source.substr(opening + 1, extent->body_end - opening - 1);

        std::vector<compiled_selector_s> selectors;
        if (!selector_text.empty()) {
            bool discarded = false;
            const bool valid = selector_parse_list(selector_text.c_str(), selectors, &discarded);
            if (!valid || discarded) accounting.loss(style_source_loss::selector);
        }
        if (selectors.empty()) accounting.loss(style_source_loss::selector);
        for(const auto& selector:selectors)accounting.b0_subset=accounting.b0_subset && b0_selector_supported(selector);

        auto declarations = compile_declarations(declaration_text,
            original.substr(opening + 1, extent->body_end - opening - 1),
            registry, diagnostics_callback, diagnostics_user_data, accounting, budget, work);

        if (frame.active && !selectors.empty() &&
            (!declarations.properties.empty() || !declarations.custom.empty() || !declarations.content.empty() ||
             !declarations.shorthands.empty() || declarations.typography_discarded))
        {
            // Reserve the whole selector group before incrementing any ID.
            if (!style_rule_ids_fit(rule_id_counter, selectors.size()))
                return source_limit_error(diagnostics_callback, diagnostics_user_data,
                    "The cumulative stylesheet rule ID capacity is exhausted.");
            charge_expansion(declarations,selectors.size(),true,budget,accounting);
            int32_t source_order = rule_id_counter;
            for (auto& sel : selectors) {
                compiled_rule_s rule;
                rule.rule_id = rule_id_counter++;
                rule.sheet_handle = sheet_handle;
                rule.layer = layer;
                rule.selector = std::move(sel);
                rule.condition = frame.condition;
                rule.typography_discarded = declarations.typography_discarded;
                rule.declarations = declarations.properties;
                rule.custom_declarations = declarations.custom;
                rule.content_declarations = declarations.content;
                rule.shorthand_declarations = declarations.shorthands;
                if(work) source_work_add(work->work_expanded_declaration_copies,
                    declarations.properties.size()+declarations.custom.size()+declarations.content.size()+declarations.shorthands.size());
                rule.source_order = source_order;
                out_rules.push_back(std::move(rule));
            }
        }

        index = extent->next;
    }
    return AETHER_OK;
}

// Preserve all diagnostic evidence, even without a public callback. B0 has
// no harmless-warning allowlist: every emitted compiler warning is currently
// unclassified and therefore rejected conservatively. General compiler return
// status and callback behavior remain unchanged.
struct compiler_diagnostic_accounting_s {
    style_source_accounting_s& accounting;
    aether_style_diagnostic_fn callback;
    void* data;
    static void emit(const char* code,const char* property,const char* value,const char* message,void* raw) {
        auto& self=*static_cast<compiler_diagnostic_accounting_s*>(raw);
        self.accounting.b0_diagnostics_clean=false;
        if(self.callback)self.callback(code,property,value,message,self.data);
    }
};

// ═══ Public API: stylesheet compilation ════════════════════════════════

aether_status_t style_source_compile(
    const char* source,
    int64_t sheet_handle,
    int32_t layer,
    std::vector<compiled_rule_s>& out_rules,
    int32_t& out_rule_id_counter,
    aether_style_diagnostic_fn diagnostics_callback,
    void* diagnostics_user_data, style_source_accounting_s* accounting,
    style_source_budget_s* budget, style_source_work_s* work)
try {
    if (!source) return AETHER_ERROR_NULL_ARG;
    style_source_budget_s staged_budget = budget ? *budget : style_source_budget_s{};
    const size_t source_size = source_charge_bytes(source, staged_budget);
    if (!style_rule_ids_fit(out_rule_id_counter, 0))
        return source_limit_error(diagnostics_callback, diagnostics_user_data,
            "The next stylesheet rule ID is invalid.");

    auto* registry = style_property_registry_get_global();
    if (!registry) return AETHER_ERROR_INVALID_STATE;

    // Both views have identical byte offsets. Selectors and the focal backdrop
    // consumer retain original tokens; other consumers keep the legacy view.
    auto staged_accounting=style_source_accounting_s::tracked();
    staged_accounting.add(staged_accounting.source_bytes, source_size, staged_accounting.max_source_bytes);
    const std::string original(source, source_size);
    if (work) source_work_add(work->work_source_bytes_copied, source_size);
    const std::string cleaned = remove_comments_accounted(original,&staged_accounting);
    if (work) source_work_add(work->work_source_bytes_copied, source_size);
    if (cleaned.size() != original.size()) return AETHER_ERROR_INVALID_STATE;

    style_sheet_layer sheet_layer = static_cast<style_sheet_layer>(layer);
    media_condition_s* always = media_condition_always();

    media_condition_allocation_scope_s media_scope;
    std::vector<compiled_rule_s> staged;
    int32_t next_rule_id = out_rule_id_counter;
    compiler_diagnostic_accounting_s diagnostics{staged_accounting,diagnostics_callback,diagnostics_user_data};
    const auto status = compile_range(
        cleaned,
        original,
        0,
        static_cast<int32_t>(cleaned.size()),
        always,
        sheet_handle,
        sheet_layer,
        registry,
        next_rule_id,
        staged,
        compiler_diagnostic_accounting_s::emit,
        &diagnostics,
        media_scope, staged_accounting, staged_budget, work);
    if (status != AETHER_OK) return status;

    // All potentially allocating preparation precedes publication. The arena
    // also owns nodes that folding discarded before producing any rule root.
    const auto reached = media_condition_allocation_scope_s::reachable_from(staged);
    if (staged.size() > out_rules.max_size() - out_rules.size())
        return source_limit_error(diagnostics_callback, diagnostics_user_data,
            "The compiled rule output capacity is exhausted.");
    static_assert(std::is_nothrow_move_constructible_v<compiled_rule_s>);
    out_rules.reserve(out_rules.size() + staged.size());
    for (auto& rule : staged) out_rules.push_back(std::move(rule));
    out_rule_id_counter = next_rule_id;
    media_scope.release_reachable(reached);
    if (accounting) *accounting = staged_accounting;
    if (budget) *budget = staged_budget;

    return AETHER_OK;
}

catch (const source_budget_exhausted&) {
    return source_limit_error(diagnostics_callback, diagnostics_user_data,
        "The cumulative stylesheet input budget is exhausted.");
}

// ═══ Public API: inline style compilation ══════════════════════════════

aether_status_t style_source_compile_inline(
    const char* source,
    std::vector<compiled_property_declaration_s>& out_properties,
    std::vector<custom_property_declaration_s>& out_custom,
    std::vector<compiled_shorthand_declaration_s>& out_shorthands,
    aether_style_diagnostic_fn diagnostics_callback,
    void* diagnostics_user_data, bool* typography_discarded, style_source_accounting_s* accounting,
    style_source_budget_s* budget, style_source_work_s* work)
try {
    if (!source) return AETHER_ERROR_NULL_ARG;
    style_source_budget_s staged_budget = budget ? *budget : style_source_budget_s{};
    const size_t source_size = source_charge_bytes(source, staged_budget);

    auto* registry = style_property_registry_get_global();
    if (!registry) return AETHER_ERROR_INVALID_STATE;

    auto staged_accounting=style_source_accounting_s::tracked();
    staged_accounting.add(staged_accounting.source_bytes, source_size, staged_accounting.max_source_bytes);
    const std::string original(source, source_size);
    if (work) source_work_add(work->work_source_bytes_copied, source_size);
    const std::string cleaned = remove_comments_accounted(original,&staged_accounting);
    if (work) source_work_add(work->work_source_bytes_copied, source_size);
    compiler_diagnostic_accounting_s diagnostics{staged_accounting,diagnostics_callback,diagnostics_user_data};
    auto result = compile_declarations(cleaned, original, registry, compiler_diagnostic_accounting_s::emit, &diagnostics, staged_accounting, staged_budget, work);

    charge_expansion(result,1,false,staged_budget,staged_accounting);
    if (typography_discarded) *typography_discarded = result.typography_discarded;
    out_properties = std::move(result.properties);
    out_custom = std::move(result.custom);
    out_shorthands = std::move(result.shorthands);
    if (accounting) *accounting = staged_accounting;
    if (budget) *budget = staged_budget;

    return AETHER_OK;
}

catch (const source_budget_exhausted&) {
    return source_limit_error(diagnostics_callback, diagnostics_user_data,
        "The cumulative inline input budget is exhausted.");
}
