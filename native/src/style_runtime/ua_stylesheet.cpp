#include "ua_stylesheet.h"

// The engine's baked-in UA sheet, Chromium-parity form controls. This text is
// byte-identical to the constant the managed host used to own; it now lives
// here so the native core is the single owner of the engine defaults. The
// string is a static literal valid for the process lifetime.
// LH-03: the inherited text defaults (colour, family, size, line-height) sit on the
// root, not on body, so an author rule on `html` (e.g. Tailwind preflight) is not
// shadowed by a directly matched UA body rule and reaches body by inheritance.
// `body:root` keeps documents that are rooted at body (no html element) as before.
// LH-03b: no UA line-height; the initial value is `normal` like Chrome (it was 1.25, so
// unstyled Segoe UI text went from 20px to 21px lines and Arial from 20px to 18px).
AETHER_API const char* aether_style_runtime_defaults_css() {
    return R"css(html, body { display: block; }
html, body:root { color: #202124; font-family: "Segoe UI"; font-size: 16px; }
body { margin: 8px; }
head, title, meta, link, style, script { display: none; }
div, form, p, section, article, header, footer, main, nav, h1, h2, h3, h4, h5, h6 { display: block; }
/* TABLES T1a: Blink html.css:259-265 `table {display:table; box-sizing:border-box; border-spacing:2px; border-collapse:separate}`.
   Only rules whose behaviour is implemented. */
table { display: table; box-sizing: border-box; border-spacing: 2px; border-collapse: separate; }
tr { display: table-row; }
td, th { display: table-cell; }
/* TABLES T3a: Blink html.css:262-306. A cell is `middle` unless its row/section/itself says otherwise (`inherit` pulls the value of
   the parent through the non-inherited property). Order matters: the tr/td rules come after the section rules. */
thead, tbody, tfoot { vertical-align: middle; }
table > tr { vertical-align: middle; }
tr { vertical-align: inherit; }
td, th { vertical-align: inherit; }
span, label, strong, em, a { display: inline; }
h1 { font-size: 2em; font-weight: 700; margin: .67em 0; }
h2 { font-size: 1.5em; font-weight: 700; margin: .83em 0; }
h3 { font-size: 1.17em; font-weight: 700; margin: 1em 0; }
h4 { font-size: 1em; font-weight: 700; margin: 1.33em 0; }
p { margin: 1em 0; }
input, button { display: inline-block; font-family: "Segoe UI"; font-size: 14px; box-sizing: border-box; }
/* Chromium UA parity for form controls: no min-width floor (a fixed author
   width must win, e.g. a 22px round button), and widget-style padding/border
   instead of the old invented values. System colors (ButtonText/ButtonBorder/
   ButtonFace/FieldText) are not supported by the engine yet, so these UA
   defaults use static light-theme literals as stand-ins. */
input { padding: 1px 0; border: 2px inset #9aa0a6; background-color: white; color: #202124; cursor: text; }
input:focus { border-color: #2563eb; }
input:invalid { border-color: #dc2626; }
button { padding: 2px 6px 3px 6px; border: 2px outset #9aa0a6; background-color: #efefef; color: #202124; cursor: default; text-align: center; }
button:hover { background-color: #e2e4e6; }
button:active { background-color: #d4d7da; }
button:disabled { opacity: .55; cursor: default; }
/* P0-10: HTML default semantics (Chromium html.css, physical-side forms; the
   engine has no logical properties). Computed values follow Chrome except for the
   divergences recorded in work/P0-10/report.md (13px monospace quirk, th alignment
   under an explicit inherited text-align, bolder/lighter, list markers). */
aside, details, summary, dl, dt, dd, ul, ol, menu, pre, hr, address, figcaption, blockquote, figure { display: block; }
li { display: list-item; }
details > summary:first-of-type { display: list-item; }
thead { display: table-header-group; }
tbody { display: table-row-group; }
tfoot { display: table-footer-group; }
caption { display: table-caption; text-align: center; }
area, base, basefont, datalist, noembed, noframes, param, rp, template { display: none; }
input[type="hidden" i] { display: none !important; }
ul, ol, menu { margin: 1em 0; padding-left: 40px; }
:is(dl, ol, ul, menu) :is(dl, ol, ul, menu) { margin-top: 0; margin-bottom: 0; }
dl { margin: 1em 0; }
dd { margin-left: 40px; }
blockquote, figure { margin: 1em 40px; }
pre { margin: 1em 0; font-family: monospace; white-space: pre; }
code, kbd, samp { font-family: monospace; }
hr { margin: .5em auto; border: 1px inset #808080; color: #808080; overflow: hidden; }
h5 { font-size: .83em; font-weight: 700; margin: 1.67em 0; }
h6 { font-size: .67em; font-weight: 700; margin: 2.33em 0; }
td, th { padding: 1px; }
th { font-weight: 700; text-align: -internal-center; }
b, strong { font-weight: 700; }
i, em { font-style: italic; }
small, sub, sup { font-size: smaller; }
/* V1a: Blink html.css:1773-1780 `sub {vertical-align: sub; font-size: smaller}` / `sup {vertical-align: super; ...}`. The other
   html.css vertical-align rows are page-margin boxes, switch/interest pseudos
   and meter/progress/select-list (-0.2em / text-bottom: elements the engine does not lay out natively). */
sub { vertical-align: sub; }
sup { vertical-align: super; }
[hidden]:where(:not([hidden="until-found" i])) { display: none; }
/* UA-C 1: cursors (Blink html/resources/html.css). The engine's :link/:any-link never match and :disabled is a host-set
   state, not the attribute, so the attribute forms are used (equivalent for static markup).
   a:-webkit-any-link / area:-webkit-any-link {cursor:pointer}: html.css:1919-1923 / :1157. label {cursor:default}: :400-402
   (inherited by the label's children even under a pointer parent). input[type=image] pointer :808-810; checkbox/radio :813,
   button-like inputs :968-973, range :1012-1018, file :794 default. Disabled input/textarea/select/button: default
   (:1110-1114 `not-allowed` exists only under the AppearanceBase `-internal-auto-base` branch, not Chrome's default).
   The disabled rule comes last so it beats input[type=image] at equal specificity, like html.css order. */
a[href], area[href] { cursor: pointer; }
label { cursor: default; }
textarea { cursor: text; }
input:is([type="checkbox" i], [type="radio" i], [type="submit" i], [type="button" i], [type="reset" i], [type="range" i], [type="file" i], [type="color" i]) { cursor: default; }
/* UA-CB: Blink html.css:811-842 / :902-907 (the AppearanceBase branches are not Chrome's default). With appearance:none these are
   what remains of the control; with the native appearance the post-cascade theme step (style_runtime_core.cpp) resets padding,
   border and radius anyway. */
input:is([type="checkbox" i], [type="radio" i]) { padding: 0; background-color: transparent; border: none; margin: 3px 3px 3px 4px; }
input[type="radio" i] { margin: 3px 3px 0 5px; }
/* Chrome computes `fieldtext` (black in the light scheme) for checkbox/radio and `graytext`-like rgb(84,84,84) when disabled
   (measured, work/UA-CB/scratch/m1.json); the engine has no system colors, same stand-in policy as the input rule above. */
input:is([type="checkbox" i], [type="radio" i]) { color: #000000; }
input:is([type="checkbox" i], [type="radio" i])[disabled] { color: #545454; }
input[type="image" i] { cursor: pointer; }
input[disabled], textarea[disabled], select[disabled], button[disabled], input:disabled, textarea:disabled, select:disabled { cursor: default; }
/* UA-C 3: replaced elements and controls clip their overflow (computed `clip`, no scroll container, no layout effect).
   Blink html.css:186-189 `video, canvas, img {overflow:clip}` (author can override: not important); :191-194
   `iframe, embed, object {overflow:clip !important}`; :1131-1134 `input:not([type=range i],[type=checkbox i],[type=radio i])
   {overflow:clip !important}`; :1345 `select:not(:-internal-list-box){overflow:clip !important}` (the base-select branch).
   `!important` in the UA layer beats author normal declarations here (cascade compares importance before layer), as in Chrome
   (an author `overflow:visible` on a text input computes clip). Not done: textarea (Chrome visible->auto, the engine has no
   textarea scroller yet), inline svg (svg.css `svg:not(:root){overflow:hidden}`, the engine has no svg element), button and
   checkbox/radio/range (visible). */
img, video, canvas { overflow: clip; }
iframe, object, embed, select { overflow: clip !important; }
input:not([type="checkbox" i]):not([type="radio" i]):not([type="range" i]) { overflow: clip !important; })css";
}
