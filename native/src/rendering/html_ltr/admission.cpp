#include "admission.h"
#include "../../style_runtime/css_variable_tokens.h"
#include "../../css/linear_gradient.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>

namespace aether::rendering::html_ltr {
std::uint32_t decode_scalar_utf8(std::string_view s, std::size_t& i) {
    if(i>=s.size()) throw Error{AETHER_ERROR_INVALID_ARGUMENT};
    unsigned c=static_cast<unsigned char>(s[i++]);
    if(c<0x80) { if(c==0) throw Error{AETHER_ERROR_INVALID_ARGUMENT}; return c; }
    unsigned count=0;std::uint32_t value=0,minimum=0;
    if(c>=0xc2 && c<=0xdf) {count=1;value=c&31;minimum=0x80;}
    else if(c>=0xe0 && c<=0xef) {count=2;value=c&15;minimum=0x800;}
    else if(c>=0xf0 && c<=0xf4) {count=3;value=c&7;minimum=0x10000;}
    else throw Error{AETHER_ERROR_INVALID_ARGUMENT};
    if(count>s.size()-i) throw Error{AETHER_ERROR_INVALID_ARGUMENT};
    for(unsigned n=0;n<count;++n) {unsigned next=static_cast<unsigned char>(s[i++]);if((next&0xc0)!=0x80)throw Error{AETHER_ERROR_INVALID_ARGUMENT};value=(value<<6)|(next&63);}
    if(value<minimum || value>0x10ffff || (value>=0xd800&&value<=0xdfff)) throw Error{AETHER_ERROR_INVALID_ARGUMENT};
    return value;
}
namespace {
[[noreturn]] void invalid() { throw Error{AETHER_ERROR_INVALID_ARGUMENT}; }
[[noreturn]] void unsupported() { throw Error{AETHER_ERROR_UNSUPPORTED}; }
[[noreturn]] void limit() { throw Error{AETHER_ERROR_LIMIT_EXCEEDED}; }
bool ws(char c) noexcept { return c==' ' || c=='\t' || c=='\r' || c=='\n'; }
bool css_ws(char c) noexcept { return ws(c) || c=='\f'; }
bool alpha(char c) noexcept { return (c>='a'&&c<='z') || (c>='A'&&c<='Z'); }
bool name_char(char c) noexcept { return alpha(c) || (c>='0'&&c<='9') || c=='-' || c==':' || c=='_'; }

std::string_view trim(std::string_view s) {while(!s.empty()&&css_ws(s.front()))s.remove_prefix(1);while(!s.empty()&&css_ws(s.back()))s.remove_suffix(1);return s;}
unsigned hex(char c) {if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;unsupported();}
std::uint32_t color(std::string_view v) {if(v.size()!=7||v.front()!='#')unsupported();std::uint32_t c=0;for(std::size_t i=1;i<v.size();++i)c=(c<<4)|hex(v[i]);return c;}
unsigned pixels(std::string_view v,unsigned lo,unsigned hi) {
    if(v.size()<3||v.substr(v.size()-2)!="px")unsupported();
    v.remove_suffix(2);
    unsigned number=0;
    for(char c:v) {if(c<'0'||c>'9')unsupported();unsigned digit=c-'0';if(number>(std::numeric_limits<unsigned>::max()-digit)/10)limit();number=number*10+digit;}
    if(number<lo||number>hi)limit();
    return number;
}
// Espejo de pixels() para porcentajes: dígitos + '%'. Fuera de rango llama
// a limit() (LIMIT_EXCEEDED), igual que pixels().
unsigned percent(std::string_view v,unsigned lo,unsigned hi) {
    if(v.size()<2||v.back()!='%')unsupported();
    v.remove_suffix(1);
    unsigned number=0;
    for(char c:v) {if(c<'0'||c>'9')unsupported();unsigned digit=c-'0';if(number>(std::numeric_limits<unsigned>::max()-digit)/10)limit();number=number*10+digit;}
    if(number<lo||number>hi)limit();
    return number;
}
// Divide un valor en palabras separadas por espacios CSS. Falso si está
// vacío o tiene más de max palabras (el compilador genérico acepta 1-2).
bool split_words(std::string_view v,std::string_view* words,std::size_t max,std::size_t& count) {
    count=0;std::size_t i=0;
    while(i<v.size()) {
        while(i<v.size()&&css_ws(v[i]))++i;
        if(i==v.size())break;
        if(count==max)return false;
        const std::size_t start=i;
        while(i<v.size()&&!css_ws(v[i]))++i;
        words[count++]=v.substr(start,i-start);
    }
    return count>0;
}
bool inherited_property(std::string_view p) {return p=="font-family"||p=="font-size"||p=="font-weight"||p=="line-height"||p=="color"||p=="text-shadow";}
// Ciclo 03 (Cambio 1): ¿empieza el valor por "linear-gradient("?
// Comparación insensible a mayúsculas; el parser decide el resto.
bool starts_gradient(std::string_view v) {
    constexpr std::string_view prefix="linear-gradient(";
    if(v.size()<prefix.size())return false;
    for(std::size_t i=0;i<prefix.size();++i)
        if(char(std::tolower(static_cast<unsigned char>(v[i])))!=prefix[i])return false;
    return true;
}
bool iequals(std::string_view a,std::string_view b) {
    if(a.size()!=b.size())return false;
    for(std::size_t i=0;i<a.size();++i)
        if(char(std::tolower(static_cast<unsigned char>(a[i])))!=char(std::tolower(static_cast<unsigned char>(b[i]))))return false;
    return true;
}
// Ciclo 04 (Cambio 1): longitud con signo para box-shadow: decimal con
// signo + sufijo "px" obligatorio, salvo el 0 sin unidad (el check del
// runtime acepta el número 0 como longitud cero; la política
// sin-unidad-a-px solo existe en el APPLY, aether_css_length_try_parse,
// css_length.cpp:369-372). Espejo de la gramática de parse_numeric_token
// (css_length.cpp:42-95): dígitos con fracción y exponente opcionales;
// la unidad "px" es insensible a mayúsculas. Un 0 con mantisa no nula que
// redondea a 0 (p. ej. 1e-999) también es falso, como en el runtime.
// Sin unidad distinta de cero → falso.
bool signed_length(std::string_view v,double& out) {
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
    if(number_end+2==v.size()&&iequals(v.substr(number_end,2),"px"))px=true;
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

// Ciclo 07 (Cambio 1): parser propio de opacity, espejo exacto de
// bi_opacity_value (builtin_properties.cpp:242-261). Un numero o un
// porcentaje. "5." se rechaza (tokeniza como 5 + delimitador: 2
// componentes). "50 %" se rechaza (espacio entre numero y %).
// "1e999" se rechaza (overflow no finito). "1e-999" se admite
// (underflow a 0.0, finito). El CLAMP es del runtime (Q1), no de aqui:
// este parser solo valida la forma; 2, -1, 150% y -50% se admiten y
// el runtime los clampa a [0,1].
static bool opacity_value(std::string_view v) {
    size_t i=0;
    if(i<v.size()&&(v[i]=='+'||v[i]=='-'))++i;
    bool has_digits=false;
    while(i<v.size()&&v[i]>='0'&&v[i]<='9'){++i;has_digits=true;}
    if(i<v.size()&&v[i]=='.'&&i+1<v.size()&&v[i+1]>='0'&&v[i+1]<='9') {
        ++i;
        while(i<v.size()&&v[i]>='0'&&v[i]<='9'){++i;has_digits=true;}
    }
    if(!has_digits)return false;
    if(i<v.size()&&(v[i]=='e'||v[i]=='E')) {
        size_t j=i+1;
        if(j<v.size()&&(v[j]=='+'||v[j]=='-'))++j;
        if(j>=v.size()||v[j]<'0'||v[j]>'9')return false;
        i=j;
        while(i<v.size()&&v[i]>='0'&&v[i]<='9')++i;
    }
    bool percent=false;
    if(i<v.size()&&v[i]=='%') { percent=true; ++i; }
    if(i!=v.size())return false;
    std::string num(v.substr(0,percent?v.size()-1:v.size()));
    char* end=nullptr;
    const double value=std::strtod(num.c_str(),&end);
    if(end==nullptr||*end!='\0'||!std::isfinite(value))return false;
    return true;
}

// Ciclo 04 (Cambio 1): una sombra de la lista, espejo de parse_component
// (shadow_values.cpp:11-81). El color y `inset` pueden rodear el grupo de
// longitudes pero nunca partirlo; color duplicado o `inset` duplicado →
// falso; más de 4 o menos de 2 longitudes → falso. `inset` se rechaza
// siempre (pérdida silenciosa en el builder, §1 S2). Los topes son los
// del kernel (render_kernel.h:374-377): blur == 0 o 1 <= blur <= 64;
// |offset|, |spread| <= 8192.
bool shadow_component(std::string_view v) {
    std::string_view w[6];std::size_t n=0;
    if(!split_words(v,w,6,n))return false;
    bool has_color=false,lengths_closed=false;
    int length_count=0;
    for(std::size_t k=0;k<n;++k) {
        auto word=w[k];
        if(iequals(word,"inset"))return false;
        if(iequals(word,"currentcolor")) {
            if(has_color)return false;
            has_color=true;
            if(length_count)lengths_closed=true;
            continue;
        }
        {
            // La misma función que usa el parser del runtime
            // (aether_color_rgba_try_parse): hex 3/4/6/8 + 148 nombres +
            // transparent. Las formas funcionales rgb()/rgba() no pueden
            // llegar aquí: el escáner de valores (:99) bloquea los
            // paréntesis para cualquier propiedad que no sea
            // background-image.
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
        if(!signed_length(word,value))return false;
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
// Ciclo 04 (Cambio 1): lista de sombras separadas por comas, espejo de
// shadow_list_parse (shadow_values.cpp:85). División simple por coma: el
// escáner ya bloquea los paréntesis, así que ninguna coma puede estar
// dentro de una función.
bool shadow_value(std::string_view v) {
    if(iequals(v,"none"))return true;
    std::size_t i=0;
    for(;;) {
        const std::size_t comma=v.find(',',i);
        const std::string_view component=comma==std::string_view::npos?v.substr(i):v.substr(i,comma-i);
        if(!shadow_component(component))return false;
        if(comma==std::string_view::npos)break;
        i=comma+1;
    }
    return true;
}
// Ciclo 13 (Cambio 1): una sombra de texto de la lista, copia token a token
// de shadow_component con tres deltas: (a) maximo 3 longitudes (la 4a es
// spread, prohibido; el `else` de longitud 3 desaparece); (b) la longitud 2
// (blur) exige value == 0 (ni <0, ni en (0,1), ni >0: la rebanada es blur 0);
// (c) `inset` se rechaza siempre (igual que box-shadow). Todo lo demas
// identico: `currentcolor`, color por aether_color_rgba_try_parse, longitudes
// cerradas por color, |offset| <= 8192, minimo 2 longitudes.
bool text_shadow_component(std::string_view v) {
    std::string_view w[6];std::size_t n=0;
    if(!split_words(v,w,6,n))return false;
    bool has_color=false,lengths_closed=false;
    int length_count=0;
    for(std::size_t k=0;k<n;++k) {
        auto word=w[k];
        if(iequals(word,"inset"))return false;
        if(iequals(word,"currentcolor")) {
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
        if(!signed_length(word,value))return false;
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
// Ciclo 13 (Cambio 1): lista de sombras de texto separadas por comas, copia
// exacta de shadow_value (division simple por coma: el escaner ya bloquea
// los parentesis, asi que ninguna coma puede estar dentro de una funcion).
bool text_shadow_value(std::string_view v) {
    if(iequals(v,"none"))return true;
    std::size_t i=0;
    for(;;) {
        const std::size_t comma=v.find(',',i);
        const std::string_view component=comma==std::string_view::npos?v.substr(i):v.substr(i,comma-i);
        if(!text_shadow_component(component))return false;
        if(comma==std::string_view::npos)break;
        i=comma+1;
    }
    return true;
}
// Ciclo 05 (Cambio 1): una función de traslación, espejo de
// parse_transform_function (transforms.cpp:146-168). El nombre va pegado al
// '(' (sin espacio: el runtime tokeniza `translate (` como ident, no como
// función); los argumentos se separan por ',' y se recortan; cada longitud
// es signed_length (:95) con |v| <= 65536 (bounded_offset del kernel,
// render_kernel.h:136). translateZ solo admite el cero (identidad).
bool transform_component(std::string_view v,bool& is_translate_z) {
    is_translate_z=false;
    const std::size_t open=v.find('(');
    if(open==std::string_view::npos||open==0||v.back()!=')')return false;
    for(std::size_t k=0;k<open;++k)if(!alpha(v[k]))return false;
    const std::string_view name=v.substr(0,open);
    const bool is_z=iequals(name,"translatez");
    is_translate_z=is_z;
    if(!is_z&&!iequals(name,"translate")&&!iequals(name,"translatex")&&!iequals(name,"translatey"))return false;
    const std::string_view inner=v.substr(open+1,v.size()-open-2);
    std::size_t argc=0;
    std::size_t i=0;
    for(;;) {
        const std::size_t comma=inner.find(',',i);
        const std::string_view arg=trim(comma==std::string_view::npos?inner.substr(i):inner.substr(i,comma-i));
        double value=0;
        if(!signed_length(arg,value))return false;
        if(std::fabs(value)>65536)return false;
        if(is_z&&value!=0.0)return false;
        ++argc;
        if(comma==std::string_view::npos)break;
        i=comma+1;
    }
    if(is_z)return argc==1;
    if(iequals(name,"translatex")||iequals(name,"translatey"))return argc==1;
    return argc>=1&&argc<=2;
}
// Ciclo 05 (Cambio 1): lista de traslaciones, espejo de parse_transform_list
// (transforms.cpp:203-232). "none" solo, o 1+ funciones; un '(' dentro de un
// argumento hace fallar signed_length (p. ej. calc(...)), así que las
// funciones anidadas se rechazan sin contar paréntesis.
bool transform_value(std::string_view v) {
    if(iequals(v,"none"))return true;
    std::size_t i=0;
    for(;;) {
        while(i<v.size()&&css_ws(v[i]))++i;
        if(i>=v.size())return false;
        const std::size_t close=v.find(')',i);
        if(close==std::string_view::npos)return false;
        bool is_z=false;
        if(!transform_component(v.substr(i,close-i+1),is_z))return false;
        i=close+1;
        while(i<v.size()&&css_ws(v[i]))++i;
        if(i>=v.size())return true;
        if(!alpha(v[i]))return false;
    }
}
void css(Node& node,std::string_view input) {
    bool gradient_layer=false; // Ciclo 03 (Cambio 3): background-image es un gradiente.
    std::size_t i=0;
    while(i<input.size()) {
        while(i<input.size()&&css_ws(input[i]))++i;
        if(i==input.size())break;
        const std::size_t start=i;
        while(i<input.size()&&input[i]!=':') {
            const unsigned c=static_cast<unsigned char>(input[i]);
            if(c>=128||input[i]=='\\'||input[i]=='/'||input[i]=='@'||input[i]=='!'||input[i]=='('||input[i]==')')unsupported();
            if(input[i]==';')invalid();
            ++i;
        }
        if(i==input.size())invalid();
        auto prop=trim(input.substr(start,i-start));++i;
        if(prop.empty())invalid();
        for(char c:prop)if(!((c>='a'&&c<='z')||c=='-'))unsupported();
        if(prop.size()>1&&prop[0]=='-'&&prop[1]=='-')unsupported();
        const std::size_t vs=i;
        while(i<input.size()&&input[i]!=';') {
            const unsigned c=static_cast<unsigned char>(input[i]);
            if(c>=128||input[i]=='\\'||input[i]=='/'||input[i]=='@'||input[i]=='!'||(prop!="background-image"&&prop!="transform"&&(input[i]=='('||input[i]==')')))unsupported();
            ++i;
        }
        auto value=trim(input.substr(vs,i-vs));if(value.empty())invalid();if(i<input.size())++i;
        if(std::any_of(node.declarations.begin(),node.declarations.end(),[&](const auto& d){return d.first==prop;}))unsupported();
        if(node.tag=="html"&&!inherited_property(prop))unsupported();
        // Ciclo 07 (Cambio 1, Q2): opacity en <body> se rechaza aqui, no
        // en verify_style. El body ES la raiz del layout y el builder
        // lanza "root opacity unsupported" (display_list_builder.cpp:429);
        // aether_display_list_build_with_styles lo caza (:1086-1087) y
        // devuelve INVALID_STATE; core() lo convierte en INTERNAL
        // (superficie -14, sonda P7: build=-2). En css() el rechazo es
        // limpio: UNSUPPORTED (-10) con el frame preservado.
        if(prop=="opacity"&&node.tag=="body")unsupported();
        if(prop=="color")node.inherited.color_rgb=color(value);
        else if(prop=="background-color") {if(value!="transparent") (void)color(value);}
        else if(prop=="background-image") {
            // Ciclo 03 (Cambio 1): linear-gradient(...) g1. El predicado es
            // la misma función que fija la evidencia del builder, así que
            // admisión y builder no pueden divergir en qué formas son g1.
            // Tras el Cambio 5 solo admite posiciones en % o sin posición.
            if(value!="none"&&starts_gradient(value)) {
                std::string source(value);
                if(!aether_linear_gradient_g1_source_supported(source.c_str()))unsupported();
                gradient_layer=true;
            } else if(value!="none") {
            // background-image: un solo url(...). El url('...') entrecomillado
            // lexa como varios tokens (función + string + cierre), así que el
            // bucle genérico de un token lo rechazaría; decode_url acepta ambas
            // formas y exige que todo el valor sea la url (url(a), url(b)
            // falla → unsupported). Sin data-URLs (espejo del gate B0).
                css_variable_lexer lexer(value.data(),value.size());
                std::string source;
                if(!lexer.decode_url(source))unsupported();
                if(source.empty())unsupported();
                if(source.size()>=5) {
                    std::string head=source.substr(0,5);
                    for(auto& c:head)c=char(std::tolower(static_cast<unsigned char>(c)));
                    if(head=="data:")unsupported();
                }
            }
        }
        else if(prop=="background-repeat") {
            // Ciclo 04 (Cambio 4a): repeat-x/repeat-y solo como palabra
            // única; en pares solo repeat/no-repeat/space/round
            // (parse_repeat, background_layers.cpp:116-133). Un par con
            // repeat-x/repeat-y fallaba en el apply del runtime (página
            // entera rc=-10); ahora se rechaza en la puerta documentada,
            // con el mismo rc.
            std::string_view w[2];std::size_t n=0;
            if(!split_words(value,w,2,n))unsupported();
            for(std::size_t k=0;k<n;++k) {auto word=w[k];if(word!="repeat"&&word!="no-repeat"&&word!="repeat-x"&&word!="repeat-y"&&word!="space"&&word!="round")unsupported();}
            if(n==2)for(std::size_t k=0;k<n;++k) {auto word=w[k];if(word=="repeat-x"||word=="repeat-y")unsupported();}
        }
        else if(prop=="background-position") {
            // Una o dos palabras, cada una keyword o longitud Npx (0..8192)
            // o porcentaje N% (0..100), espejo del gate B0 (:388).
            // Ciclo 04 (Cambio 4b): deliberadamente permisivo por palabra:
            // un par con ejes en conflicto (p. ej. "left right") lo descarta
            // el apply con chequeo del compilador al valor inicial "0% 0%"
            // (el resultado correcto según CSS); restringir la rama sería
            // una regresión (la página hoy renderiza).
            std::string_view w[2];std::size_t n=0;
            if(!split_words(value,w,2,n))unsupported();
            for(std::size_t k=0;k<n;++k) {
                auto word=w[k];
                if(word=="left"||word=="center"||word=="right"||word=="top"||word=="bottom")continue;
                if(word.size()>=2&&word.back()=='%') {(void)percent(word,0,100);continue;}
                (void)pixels(word,0,8192);
            }
        }
        else if(prop=="background-size") {
            // auto|cover|contain, o una o dos longitudes Npx (0..8192) / N%
            // (0..8192), espejo del gate B0 (:389).
            if(value!="auto"&&value!="cover"&&value!="contain") {
                std::string_view w[2];std::size_t n=0;
                if(!split_words(value,w,2,n))unsupported();
                for(std::size_t k=0;k<n;++k) {
                    auto word=w[k];
                    if(word=="auto")continue;
                    if(word.size()>=2&&word.back()=='%') {(void)percent(word,0,8192);continue;}
                    (void)pixels(word,0,8192);
                }
            }
        }
        else if(prop=="box-shadow") {
            // Ciclo 04 (Cambio 1): parser propio px-only, espejo de la
            // estructura del parser del runtime (shadow_list_parse,
            // shadow_values.cpp:85; parse_component :11-81). `none` →
            // lista vacía; una o varias sombras separadas por coma; cada
            // sombra 2–4 longitudes + color opcional + `inset` opcional.
            // `inset` se rechaza siempre (pérdida silenciosa en el
            // builder); los topes del kernel (blur 0 o 1..64, |offset| y
            // |spread| <= 8192) se comprueban aquí (§2.5 R2).
            if(!shadow_value(value))unsupported();
        }
        else if(prop=="text-shadow") {
            // Ciclo 13 (Cambio 1): parser propio px-only, espejo de la
            // estructura del parser del runtime (shadow_list_parse,
            // shadow_values.cpp:85; parse_component :11-81, box=false).
            // `none` -> lista vacia; una o varias sombras separadas por
            // coma; cada sombra 2-3 longitudes + color opcional.
            // blur debe ser == 0 (rebanada blur 0); inset y spread se
            // rechazan siempre (perdida silenciosa en el runtime, §2.5
            // R2); los topes del kernel (|offset| <= 8192) se comprueban
            // aqui. Controles: la propiedad se rechaza en input/button
            // (la ruta atomica no emite sombras y la legacy queda fuera
            // del slice); la rejilla 1/64 la aplica el kernel (grid()).
            if(node.tag=="input"||node.tag=="button")unsupported();
            if(!text_shadow_value(value))unsupported();
        }
        else if(prop=="overflow"||prop=="overflow-x"||prop=="overflow-y") {
            // Ciclo 14 (Cambio 1): keywords del runtime (builtin_properties.cpp:817-857
            // longhands, :1684-1708 shorthand). Longhands: 1 palabra; shorthand: 1-2.
            // `inherit`/`initial`/`unset`/globales se rechazan: los gates (Cambios 2
            // y 4) pinnean valores COMPUTADOS y un global haria depender el
            // computado del padre. La rama va DESPUES de la guarda de html (:373):
            // `overflow` no esta en inherited_property (:70), asi que html sigue
            // rechazando ahi (S-13/B-13). El escaner (:368) ya rechaza `(`/`)`
            // salvo background-image/transform; los valores de overflow no llevan
            // parentesis.
            std::string_view w[2];std::size_t n=0;
            if(!split_words(value,w,2,n))unsupported();
            if(prop!="overflow"&&n!=1)unsupported();
            for(std::size_t k=0;k<n;++k) {
                const std::string_view word=w[k];
                if(word!="visible"&&word!="hidden"&&word!="auto"&&word!="scroll"&&word!="clip")unsupported();
            }
            // Ciclo 14 (Cambio 1, Q3): overflow no-visible en <body> se rechaza
            // AQUI, no en verify_style. El body ES la raiz del layout
            // (layout_engine.cpp:2715, root_el = body) y build_scroll rechaza
            // cualquier entrada de scroll cuya caja sea la raiz
            // (display_list_builder.cpp:1400-1413: INVALID_STATE -> -2 -> core()
            // -> INTERNAL -14). Un `overflow-x:scroll` en body emite chrome
            // siempre (scrollbar_is_visible, scrollbar_geometry.cpp:11-16) aunque
            // no haya desborde, asi que el -14 es alcanzable sin desborde. En
            // css() el rechazo es limpio: UNSUPPORTED (-10) con el frame
            // preservado. `visible` en body se admite (valor por defecto; no
            // crea estado de scroll). La comprobacion es por palabra y va DENTRO
            // de la rama, tras split_words: `overflow:visible visible` debe
            // admitirse y su valor crudo ("visible visible") != "visible".
            // Espejo del guarda de opacity en body (:381).
            if(node.tag=="body")for(std::size_t k=0;k<n;++k)if(w[k]!="visible")unsupported();
            // Ciclo 15 (Cambio 4): la Edicion 1b del ciclo 14 se LEVANTA.
            // La 1b rechazaba y=scroll/hidden en css() porque el gate de
            // verify_style (Cambio 2 del ciclo 14) los rechazaba dentro de
            // require() -> INTERNAL -14. El ciclo 15 abre el conjunto
            // vertical en verify_style (Cambio 2: SCROLL y HIDDEN admitidos),
            // asi que el rechazo en css() ya no tiene razon: levantar la 1b
            // SIN abrir la puerta 5 daria -14 (misma trampa que documento el
            // ciclo 14); las dos van juntas. La divergencia documentada por
            // la 1b (`overflow:scroll clip` computa (scroll,hidden) y
            // rechazaba en verify_style con -14) se CIERRA: con el vertical
            // abierto, ese par computa admitido y rinde rc=0 (fila S-V19/
            // B-V19). La regla de body (Q3, arriba, :496-510) sigue intacta:
            // overflow no-visible en body sigue rechazando en css().
        }
        else if(prop=="transform") {
            // Ciclo 05 (Cambio 1): parser propio px-only, espejo de la
            // estructura del parser del runtime (parse_transform_list,
            // transforms.cpp:203-232; parse_transform_function :146-168).
            // `none` → lista vacía; una o varias traslaciones; translateZ
            // solo identidad. Escala, rotación, skew y matrix se rechazan
            // aquí (§2.5 R2); los topes del kernel (|dx|,|dy| <= 65536)
            // se comprueban por función.
            if(!transform_value(value))unsupported();
        }
        else if(prop=="opacity") {
            // Ciclo 07 (Cambio 1): parser propio, espejo de bi_opacity_value
            // (builtin_properties.cpp:242-261). Un numero o porcentaje; el
            // runtime clampa a [0,1] (Q1), asi que 2, -1, 150% y -50% se
            // admiten. Sin topes aqui.
            if(!opacity_value(value))unsupported();
        }
        else if(prop=="border-color") (void)color(value);
        else if(prop=="font-family") {if(value!="AetherLTR")unsupported();}
        else if(prop=="font-size")node.inherited.font_size=pixels(value,8,48);
        else if(prop=="line-height")node.inherited.line_height=pixels(value,8,96);
        else if(prop=="font-weight") {if(value!="400"&&value!="700")unsupported();node.inherited.font_weight=value=="400"?400:700;}
        else if(prop=="width") {if(value!="auto") (void)pixels(value,1,2048);}
        else if(prop=="height") {
            // Ciclo 15 (Cambio 1): rama `height` para cajas de bloque
            // no-raiz. Espejo de la rama `width` (:564): `auto` se salta
            // (el valor por defecto); px se acota a 1..2048 con pixels()
            // (fuera de rango -> limit(), -11, NO -10; precedente S-I21,
            // width:3000px en img). `height` en <input>/<button> se
            // rechaza aqui (puerta 8, controles: su camino atomico no
            // admite altura explicita; en B0 lo rechaza verify_style,
            // Cambio 3). `height` en <body> (no-auto) se rechaza aqui
            // (puerta 9, espejo de la regla Q3 de overflow en body del
            // ciclo 14 y de opacity en body del ciclo 08: el body ES la
            // raiz del layout y build_scroll rechaza la raiz con -14).
            // `height` en <html> nunca llega aqui: la guarda de :373 la
            // rechaza (no esta en inherited_property, :70). Para `img` se
            // conserva el comportamiento exacto de la rama vieja (pixels
            // sin salto de "auto": height:auto en img sigue rechazando,
            // como hoy; no se toca).
            if(node.tag=="input"||node.tag=="button")unsupported();
            if(node.tag=="body"&&value!="auto")unsupported();
            if(node.tag=="img")pixels(value,1,2048);
            else if(value!="auto") (void)pixels(value,1,2048);
        }
        else if(prop=="border-style") {if(value!="none"&&value!="solid")unsupported();}
        else if(prop=="margin-top"||prop=="margin-right"||prop=="margin-bottom"||prop=="margin-left"||prop=="padding-top"||prop=="padding-right"||prop=="padding-bottom"||prop=="padding-left"||prop=="border-width") (void)pixels(value,0,128);
        else unsupported();
        node.declarations.emplace_back(prop,value);
    }
    // Ciclo 03 (Cambio 3): con gradiente, background-size solo admite
    // auto/cover/contain (o una lista de palabras todas auto, idéntica a
    // auto). Con longitudes explícitas la baldosa puede ser
    // arbitrariamente pequeña y el desbordamiento afloraría como INTERNAL;
    // aquí es un rechazo limpio. El post-bucle cubre ambos órdenes de
    // declaración (size antes o después de image).
    if(gradient_layer) {
        for(const auto& d:node.declarations) {
            if(d.first!="background-size")continue;
            const auto& v=d.second;
            if(v=="auto"||v=="cover"||v=="contain")continue;
            std::string_view w[2];std::size_t n=0;
            bool all_auto=false;
            if(split_words(v,w,2,n)) {
                all_auto=true;
                for(std::size_t k=0;k<n;++k)if(w[k]!="auto")all_auto=false;
            }
            if(!all_auto)unsupported();
        }
    }
    if(node.inherited.line_height<node.inherited.font_size)unsupported();
}
class Recognizer {
    std::string_view source;std::size_t at=0;Inventory result;std::uint32_t profile;
    bool starts(std::string_view v) const {return source.substr(at,v.size())==v;}
    void expect(char c) {if(at>=source.size()||source[at]!=c)invalid();++at;}
    std::string_view name() {const auto begin=at;if(at>=source.size()||!alpha(source[at]))invalid();while(at<source.size()&&name_char(source[at]))++at;return source.substr(begin,at-begin);}
    void text(Node& n,std::string_view s) {
        bool previous=false;
        for(std::size_t i=0;i<s.size();) {
            const auto cp=decode_scalar_utf8(s,i);
            if(cp=='&')unsupported();
            if(!repertoire_scalar(cp))unsupported();
            if(cp==' '&&(previous||i==1||i==s.size()))unsupported();
            previous=cp==' ';
            if(result.scalar_count==4096)limit();
            ++result.scalar_count;
        }
        n.text.assign(s);
    }
    void attribute_text(std::string& destination,std::string_view value) {
        std::size_t count=0;
        for(std::size_t i=0;i<value.size();) {
            const auto cp=decode_scalar_utf8(value,i);
            if(cp=='&'||cp=='<'||!repertoire_scalar(cp))unsupported();
            if(count==256||result.scalar_count==4096)limit();
            ++count;++result.scalar_count;
        }
        destination.assign(value);
    }
    // Ciclo 12 (Cambio 1, Edición 2): <img> void con src/style/alt.
    // Espeja control_attributes y el espaciado genérico de opening():
    // exactamente un espacio tras el nombre del tag; entre atributos, los
    // espacios se saltan como en el camino genérico. '/' (autocierre) ->
    // unsupported() (la gramática authored de superficie es estricta).
    // Tras css(), exige width y height declarados con valores que terminen
    // en `px`, rechazando "auto" explícitamente: css() salta la validación
    // de "auto" (:427) pero lo registra (:431), y verify_style lo aceptaría
    // (session_validation.h:66) — sin este chequeo, width:auto se colaría
    // (M3, Rev 2).
    void img_attributes(Node& node) {
        const auto after_name=at;
        while(at<source.size()&&source[at]==' ')++at;
        if(at>=source.size())invalid();
        if(at==after_name||at-after_name!=1)unsupported();
        bool src=false,style=false,alt=false;
        // D3: el primer atributo NO exige otro espacio (el chequeo previo
        // ya consumió el único espacio tras el tag); los siguientes sí
        // (≥1 espacio entre atributos, saltados como en el camino genérico).
        // Sin esta distinción, la primera iteración caía en
        // `at==separator` y todo <img> rechazaba con -10 en admisión.
        bool first=true;
        for(;;) {
            const auto separator=at;
            while(at<source.size()&&source[at]==' ')++at;
            if(at==source.size())invalid();
            if(source[at]=='>') {++at;break;}
            if(source[at]=='/'||ws(source[at]))unsupported();
            if(!first&&at==separator)unsupported();
            first=false;
            const auto attr=name();expect('=');expect('"');const auto begin=at;
            while(at<source.size()&&source[at]!='"')++at;
            if(at==source.size())invalid();
            const auto val=source.substr(begin,at-begin);++at;
            bool* seen=nullptr;
            if(attr=="src")seen=&src;
            else if(attr=="style")seen=&style;
            else if(attr=="alt")seen=&alt;
            else unsupported();
            if(*seen)unsupported();
            *seen=true;
            if(attr=="src") {
                if(val.empty())unsupported();
                node.src.assign(val);
            } else if(attr=="style")css(node,val);
            // alt: opcional, ignorado (no se guarda ni se valida su contenido).
        }
        if(!src||!style)unsupported();
        bool width_px=false,height_px=false;
        for(const auto& d:node.declarations) {
            if(d.first=="width"&&d.second.size()>=2&&d.second.substr(d.second.size()-2)=="px")width_px=true;
            if(d.first=="height"&&d.second.size()>=2&&d.second.substr(d.second.size()-2)=="px")height_px=true;
        }
        if(!width_px||!height_px)unsupported();
    }
    void control_attributes(Node& node) {
        bool type=false,value=false,placeholder=false,style=false;
        for(;;) {
            const auto separator=at;
            while(at<source.size()&&source[at]==' ')++at;
            if(at==source.size())invalid();
            if(source[at]=='>') {++at;break;}
            if(at==separator||source[at]=='/'||ws(source[at]))invalid();
            const auto attr=name();expect('=');expect('"');const auto begin=at;
            while(at<source.size()&&source[at]!='"')++at;
            if(at==source.size())invalid();
            const auto val=source.substr(begin,at-begin);++at;
            bool* seen=nullptr;
            if(attr=="type")seen=&type;
            else if(attr=="style")seen=&style;
            else if(node.input()&&attr=="value")seen=&value;
            else if(node.input()&&attr=="placeholder")seen=&placeholder;
            else unsupported();
            if(*seen)invalid();
            *seen=true;
            if(attr=="type") {
                if(node.input() ? (val!="text"&&val!="password") : val!="button")unsupported();
                node.type.assign(val);
            } else if(attr=="style")css(node,val);
            else if(attr=="value")attribute_text(node.value,val);
            else attribute_text(node.placeholder,val);
        }
        if(!type)invalid();
        if(result.control_count==32)limit();
        ++result.control_count;
    }
    void opening(Node& node) {
        expect('<');const auto tag=name();node.tag.assign(tag);
        if(tag!="html"&&tag!="body"&&tag!="div"&&tag!="h1"&&tag!="p"&&tag!="img"&&!(profile==2&&(tag=="input"||tag=="button")))unsupported();
        if(tag=="img"){img_attributes(node);return;}
        if(node.control()){control_attributes(node);return;}
        const auto after_name=at;
        while(at<source.size()&&source[at]==' ')++at;
        if(at>=source.size())invalid();
        if(source[at]=='>'){++at;return;}
        if(source[at]=='/')unsupported();
        if(at==after_name||at-after_name!=1)unsupported();
        const auto attribute=name();if(attribute!="style")unsupported();
        expect('=');expect('"');const auto begin=at;
        while(at<source.size()&&source[at]!='"')++at;
        if(at==source.size())invalid();
        const auto value=source.substr(begin,at-begin);++at;
        while(at<source.size()&&source[at]==' ')++at;
        if(at>=source.size())invalid();
        if(source[at]!='>')unsupported();
        ++at;
        css(node,value);
    }
    void closing(const std::string& tag) {
        expect('<');expect('/');const auto close=name();
        if(close!=tag)invalid();
        while(at<source.size()&&source[at]==' ')++at;
        expect('>');
    }
    std::size_t element(std::size_t parent,unsigned depth) {
        if(depth>16||result.nodes.size()==256)limit();
        if(starts("<!--")||starts("<!")||starts("<?"))unsupported();
        Node node;node.parent=parent;if(parent!=Node::no_parent)node.inherited=result.nodes[parent].inherited;
        opening(node);
        if(parent==Node::no_parent) {if(node.tag!="html")unsupported();}
        else {const auto& p=result.nodes[parent].tag;if(p=="html"){if(node.tag!="body"||!result.nodes[parent].children.empty())unsupported();}else if(node.tag!="div"&&node.tag!="h1"&&node.tag!="p"&&node.tag!="img"&&!(profile==2&&node.control()))unsupported();}
        if(node.inherited.line_height<node.inherited.font_size)unsupported();
        const auto index=result.nodes.size();result.nodes.push_back(std::move(node));
        if(parent!=Node::no_parent)result.nodes[parent].children.push_back(index);
        if(result.nodes[index].input())return index;
        if(result.nodes[index].tag=="img")return index;
        if(result.nodes[index].leaf()) {
            if(result.leaf_count==64)limit();
            ++result.leaf_count;
            const auto begin=at;while(at<source.size()&&source[at]!='<')++at;
            text(result.nodes[index],source.substr(begin,at-begin));
            if(!starts("</")) {if(at==source.size())invalid();unsupported();}
            if(result.nodes[index].tag=="button"&&result.nodes[index].text.empty())invalid();
        } else {
            for(;;) {
                const auto begin=at;while(at<source.size()&&ws(source[at]))++at;
                if(at!=begin)result.nodes[index].trivia.push_back({result.nodes[index].children.size(),std::string(source.substr(begin,at-begin))});
                if(starts("</"))break;
                if(at>=source.size())invalid();
                if(source[at]!='<')unsupported();
                element(index,depth+1);
            }
            if(result.nodes[index].tag=="html"&&result.nodes[index].children.size()!=1)invalid();
        }
        closing(result.nodes[index].tag);return index;
    }
public:
    explicit Recognizer(std::string_view s,std::uint32_t p):source(s),profile(p){}
    Inventory run() {
        if(source.empty())invalid();
        if(source.size()>65536)limit();
        // Validate complete bytes, including rejected markup and style values.
        for(std::size_t i=0;i<source.size();) (void)decode_scalar_utf8(source,i);
        if(starts("<!doctype html>"))at+=15;
        element(Node::no_parent,1);
        if(at!=source.size())invalid();
        return std::move(result);
    }
};
}
Inventory admit(std::string_view html,std::uint32_t profile) {if(profile!=1&&profile!=2)invalid();return Recognizer(html,profile).run();}
}
