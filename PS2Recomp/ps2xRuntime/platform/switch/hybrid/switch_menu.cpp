// The in-game menu (Minus + Plus together): performance and graphics settings changed while the
// game runs, and save states. Input comes from pollSwitchInput
// (main thread); the menu is drawn into the native frame by the game thread at the frame's end
// (celosia_menu_frame, from sotc_native's frame end) as 2D screen draws over everything else.
// Settings persist in sdmc:/switch/celosia_nx/menu.cfg as key=value lines.
// v149: every text in English, Spanish and Brazilian Portuguese (the console's language by default),
// sliders for ordered choices, and red notes for choices that need more of the display.
#include "live_settings.hpp"
#include "runtime/native_renderer.h"
#include "runtime/native_tuning.h"
#include <switch.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <mutex>
#include <string>
#include <vector>

namespace {
#include "../../vita/raylib/default_font.inc"
#include "title_font.inc" // v171

using celosia::live::settings;

constexpr uint64_t MenuId = 0xC0DE000000000000ull;
constexpr uint64_t FontTexture = MenuId | 0xF0F0u;
constexpr uint64_t TitleTexture = MenuId | 0xF0F1u; // v171: the title in Cinzel
constexpr const char *ConfigPath = "sdmc:/switch/celosia_nx/menu.cfg";

// A text in the menu's three languages: English, Spanish, Brazilian Portuguese (UTF-8).
struct Text {
    const char *en = "", *es = "", *pt = "";
};
int language = 0; // the language shown: 0 English, 1 Spanish, 2 Portuguese, 3 French, 4 German, 5 Italian (v193b)
#include "menu_tr_extra.inc" // v193b: French, German, Italian, keyed by the English text
const char *trExtra(const char *en, int which) // which: 1 French, 2 German, 3 Italian; nullptr if not translated
{
    for (const auto &row : kTrExtra)
        if (!std::strcmp(row[0], en)) return row[which];
    return nullptr;
}
const char *tr(const Text &t)
{
    if (language >= 3 && t.en) {
        const char *x = trExtra(t.en, language - 2);
        if (x) return x;
        // The profiles' labels: a text + " (docked)" / " (handheld)", each part translated (kept per language).
        static std::deque<std::pair<std::string, std::string>> composed[3]; // (a deque: earlier pointers stay valid)
        auto &cache = composed[language - 3];
        for (const auto &c : cache)
            if (c.first == t.en) return c.second.c_str();
        const std::string en = t.en;
        for (const char *suffix : {" (docked)", " (handheld)"}) {
            const size_t n = std::strlen(suffix);
            if (en.size() > n && en.compare(en.size() - n, n, suffix) == 0) {
                const char *head = trExtra(en.substr(0, en.size() - n).c_str(), language - 2), *tail = trExtra(suffix, language - 2);
                if (head && tail) {
                    cache.emplace_back(en, std::string(head) + tail);
                    return cache.back().second.c_str();
                }
            }
        }
        return t.en;
    }
    return language == 1 ? t.es : language == 2 ? t.pt : t.en;
}
Text same(const char *t) { return {t, t, t}; }
const Text Yes{"On", "Sí", "Sim"}, No{"Off", "No", "Não"};

enum class Kind { Choice, Slider, Action };
struct Item {
    const char *key;
    Text label;
    Kind kind;
    std::vector<Text> values; // empty: an action
    int value = 0;
    Text help;
    int warnFrom = -1; // values from this index on show `warn` in red
    Text warn;
    std::vector<Text> valueHelp; // v168: help of each value (shown in place of `help` when not empty)
    bool advanced = false; // v171: in the Graphics tab's "Advanced graphics" group (shown when it is open)
    int lock = 0; // v170: 1 needs the LSFG folder, 2 needs the texture pack's folder, 3 a 4-core process (else fixed at its first value)
                  // v194: 4 a cheat (off and fixed while hard mode is on), 5 hard mode (fixed on until the game is saved)
    // v189 per-mode profiles: `dock` marks the docked profile's copy of a graphics option (key + "_d"), shown only
    // while "Separate profiles per mode" is on; `altLabel` is the label used while it is on (when not empty).
    bool dock = false;
    Text altLabel{nullptr, nullptr, nullptr};
};
// v170: what the SD card holds, looked at once when the menu loads (the game does not see them change).
bool lsfgFound = false, packFound = false, fourCores = false;
bool advancedOpen = false; // v171
bool advancedDockOpen = false; // v189: the docked profile's "Advanced graphics" group
bool dockProfileSaved = false; // v189: menu.cfg held the docked profile (else it starts as a copy of the handheld one)
// v171: an on/off option (its two values On and Off, either order): drawn as a switch, changed only with A.
bool isToggle(const Item &i)
{
    if (i.kind != Kind::Choice || i.values.size() != 2) return false;
    const char *a = i.values[0].en, *b = i.values[1].en;
    return (!std::strcmp(a, "On") && !std::strcmp(b, "Off")) || (!std::strcmp(a, "Off") && !std::strcmp(b, "On"));
}
bool toggleOn(const Item &i) { return !std::strcmp(i.values[i.value].en, "On"); }
// v194 (the user's request): hard mode, once turned on, stays on until the game is saved on the memory card
// (sceMcWrite to a save file: settings().memcardSaves); the cheats are off and cannot be turned on while it is on.
bool hardLocked = false;     // kept in menu.cfg (hardlock=1) so a restart does not free it
uint32_t hardSavesSeen = 0;  // memcardSaves when it was locked (or when the menu loaded)
bool aaNewIndices = false;   // v194: menu.cfg's aa values already after SMAA's insertion (aa194=1)
int value(const char *key);
bool locked(const Item &i)
{
    return (i.lock == 1 && !lsfgFound) || (i.lock == 2 && !packFound) || (i.lock == 3 && !fourCores) ||
           (i.lock == 4 && value("hard") == 1) || (i.lock == 5 && hardLocked && i.value == 1);
}
void detectFolders()
{
    fourCores = native_renderer::threads::core3Allowed(); // v170: the forwarder's core mask includes core 3
    // v173m: the shader cache prepared as Cemu-nx's (Cache/Quality, Cache/Performance)
    for (const char *m : {"sdmc:/switch/celosia_nx/lsfg/Cache/Performance/manifest.bin", "sdmc:/switch/celosia_nx/lsfg/Cache/Quality/manifest.bin"})
        if (FILE *f = std::fopen(m, "r")) { std::fclose(f); lsfgFound = true; }
    if (DIR *d = opendir("sdmc:/switch/celosia_nx/textures/pandavenom")) {
        while (const dirent *e = readdir(d))
            if (e->d_name[0] != '.') { packFound = true; break; }
        closedir(d);
    }
}
struct Tab {
    Text name;
    std::vector<Item> items;
};

std::mutex lock;
bool open = false, loaded = false;
int tab = 0, row = 0;
std::vector<Tab> tabs;
std::string status;
uint64_t statusUntil = 0;
// Overlay: 0 off, 1 FPS, 2 FPS + GPU + resolution.

uint64_t nowNs() { return armTicksToNs(armGetSystemTick()); }

void build()
{
    tabs = {
        {{"Graphics", "Gráficos", "Gráficos"}, {
            // v168: presets. Choosing one sets the graphics options below at once; changing any of them after
            // shows "Custom". Frame generation, the counter and the menu's own options are left as they are.
            {"preset", {"Preset", "Perfil", "Perfil"}, Kind::Choice,
             {{"Custom", "Personalizado", "Personalizado"}, {"Performance", "Rendimiento", "Desempenho"},
              {"Balanced", "Balanceado", "Equilibrado"}, {"Quality", "Calidad", "Qualidade"},
              {"PS3 quality", "Calidad PS3", "Qualidade PS3"}, {"Remaster mode", "Modo remaster", "Modo remaster"},
              {"PS2 graphics", "Gráficos PS2", "Gráficos PS2"}}, 0,
             {"", "", ""}, -1, {"", "", ""},
             {{"Your own settings.", "Tus propios ajustes.", "Seus próprios ajustes."},
              {"PS2 resolution (720p docked), extras off. Helps reach 60 FPS.",
               "Resolución de PS2 (720p en dock), extras desactivados. Ayuda a alcanzar 60 FPS.",
               "Resolução do PS2 (720p no dock), extras desligados. Ajuda a alcançar 60 FPS."},
              {"540p (900p docked), hard shadows, sliders at their minimum. For 45 FPS.",
               "540p (900p en dock), sombras duras, deslizadores al mínimo. Para 45 FPS.",
               "540p (900p no dock), sombras duras, controles no mínimo. Para 45 FPS."},
              {"Maximum resolution, the other options at their middle, detail distance 1x. For 30 FPS.",
               "Resolución máxima, el resto de opciones a la mitad, distancia de detalle 1x. Para 30 FPS.",
               "Resolução máxima, as outras opções no meio, distância de detalhe 1x. Para 30 FPS."},
              {"Everything at its maximum + Panda Venom HD textures, for 30 FPS. May need overclocking in some scenes.",
               "Todo al máximo + texturas HD Panda Venom, para 30 FPS. Podría requerir overclock en ciertas escenas.",
               "Tudo no máximo + texturas HD Panda Venom, para 30 FPS. Pode exigir overclock em certas cenas."},
              // v225 (the user's request)
              {"Everything at its maximum, the sophisticated graphics and Panda Venom HD textures, for 30 FPS. Needs overclocking or dynamic resolution.",
               "Todo al máximo, gráficos sofisticados y texturas HD Panda Venom, para 30 FPS. Requiere overclock o resolución dinámica.",
               "Tudo no máximo, gráficos sofisticados e texturas HD Panda Venom, para 30 FPS. Requer overclock ou resolução dinâmica."},
              {"The game as it looked on PS2: original resolution (720p docked) and textures, no extras, soft CRT filter and a 4:3 picture.",
               "El juego como se veía en PS2: resolución (720p en dock) y texturas originales, sin extras, filtro CRT suave e imagen 4:3.",
               "O jogo como era no PS2: resolução (720p no dock) e texturas originais, sem extras, filtro CRT suave e imagem 4:3."}}},
            // v209 (the user's picks): field of view and aspect, outside the advanced group, one setting for both modes.
            {"fov", {"Field of view", "Campo de visión", "Campo de visão"}, Kind::Slider,
             {same("-20%"), same("-10%"), {"Original", "Original", "Original"}, same("+10%"), same("+20%"), same("+30%"), same("+40%")}, 2,
             {"How much of the world the camera takes in. Wider shows more around Wander (a little more GPU).",
              "Cuánto del mundo abarca la cámara. Más amplio muestra más alrededor de Wander (algo más de GPU).",
              "Quanto do mundo a câmera abrange. Mais amplo mostra mais em volta de Wander (um pouco mais de GPU)."}},
            {"aspect", {"Aspect ratio", "Relación de aspecto", "Proporção da tela"}, Kind::Choice, {same("16:9"), same("4:3")}, 0,
             {"16:9: the game's widescreen mode. 4:3: the original picture with black bars at the sides.",
              "16:9: el modo panorámico del juego. 4:3: la imagen original con barras negras a los lados.",
              "16:9: o modo widescreen do jogo. 4:3: a imagem original com barras pretas nas laterais."}},
            // v226 (the user's request: the picture looked washed out): deeper blacks, the whites kept. v235 (the user's request):
            // with the field of view and the aspect, outside the advanced group, one setting for both modes.
            {"contrast", {"Contrast", "Contraste", "Contraste"}, Kind::Slider,
             {same("-3"), same("-2"), same("-1"), {"Original", "Original", "Original"}, same("+1"), same("+2"), same("+3")}, 3,
             {"Positive: deeper blacks and more contrast in the midtones, without burning the whites. Negative: softer, lifted blacks.",
              "Positivo: negros más profundos y más contraste en los tonos medios, sin quemar los blancos. Negativo: más suave, negros más claros.",
              "Positivo: pretos mais profundos e mais contraste nos tons médios, sem estourar os brancos. Negativo: mais suave, pretos mais claros."}},
            // v171: the group's entry (A opens / closes it); every option below it but frame generation's two.
            {"advanced", {"Advanced graphics", "Gráficos avanzados", "Gráficos avançados"}, Kind::Action, {}, 0,
             {"Shows or hides every graphics option (the presets set them for you).",
              "Muestra u oculta todas las opciones de gráficos (los perfiles las ajustan por ti).",
              "Mostra ou oculta todas as opções de gráficos (os perfis as ajustam para você)."}},
            {"fps", {"Frame cap", "Límite de FPS", "Limite de FPS"}, Kind::Slider, {same("30"), same("45"), same("60")}, 0,
             {"Real frames per second. 45: one, one and two refreshes in turn.",
              "Fotogramas reales por segundo. 45: uno, uno y dos refrescos por turnos.",
              "Quadros reais por segundo. 45: um, um e dois refrescos alternados."}},
            {"reshandheld", {"Resolution (handheld)", "Resolución (portátil)", "Resolução (portátil)"}, Kind::Slider,
             {{"Original", "Original", "Original"}, same("540p"), same("720p")}, 2,
             {"Used in handheld mode; changes at once. Original: the PS2's 448 lines.",
              "Se usa en modo portátil; cambia al momento. Original: las 448 líneas de la PS2.",
              "Usada no modo portátil; muda na hora. Original: as 448 linhas do PS2."}},
            {"resdocked", {"Resolution (docked)", "Resolución (dock)", "Resolução (dock)"}, Kind::Slider,
             {same("720p"), same("900p"), same("1080p")}, 2,
             {"Used in the dock; changes at once. Above 720p it is drawn sharper and scaled to the output.",
              "Se usa en el dock; cambia al momento. Por encima de 720p se dibuja más nítido y se escala a la salida.",
              "Usada no dock; muda na hora. Acima de 720p é desenhada mais nítida e escalada para a saída."}},
            // v170: its own mode, independent of the presets (user): each mode's least scale. Key "drsmode" (v169's
            // on/off "drs" is not read: an old setting starts off).
            {"drsmode", {"Dynamic resolution", "Resolución dinámica", "Resolução dinâmica"}, Kind::Choice,
             {No, {"Quality", "Calidad", "Qualidade"}, {"Balanced", "Balanceado", "Equilibrado"}, {"Performance", "Rendimiento", "Desempenho"}}, 0,
             {"Lowers the resolution only while the GPU is above 87 %. Down to: Quality 80 %, Balanced 70 %, Performance 60 %.",
              "Baja la resolución solo mientras la GPU pasa del 87 %. Hasta: Calidad 80 %, Balanceado 70 %, Rendimiento 60 %.",
              "Baixa a resolução só enquanto a GPU passa de 87 %. Até: Qualidade 80 %, Equilibrado 70 %, Desempenho 60 %."}},
            {"upscale", {"Upscaling filter", "Filtro de escalado", "Filtro de escala"}, Kind::Choice,
             {{"Bilinear", "Bilineal", "Bilinear"}, {"Bicubic (sharper)", "Bicúbico (más nítido)", "Bicúbico (mais nítido)"},
              same("FSR 1")}, 0, // v226: FSR 1 (EASU)
             {"How a picture drawn below the output's resolution is enlarged. FSR 1: AMD's edge-adaptive upscaling, cleaner edges (a little more GPU).",
              "Cómo se amplía la imagen cuando se dibuja por debajo de la resolución de salida. FSR 1: el escalado de AMD que sigue los bordes, más limpios (algo más de GPU).",
              "Como a imagem é ampliada quando é desenhada abaixo da resolução de saída. FSR 1: a escala da AMD que segue as bordas, mais limpas (um pouco mais de GPU)."}},
            {"aa", {"Anti-aliasing", "Antialiasing", "Antisserrilhamento"}, Kind::Slider,
             {No, same("FXAA"), same("SMAA"), same("MSAA 2x"), same("MSAA 4x"), same("MSAA 4x + FXAA"), same("MSAA 4x + SMAA")}, 0,
             {"Smooths jagged edges. MSAA costs more GPU (most at high resolutions); FXAA is light; SMAA is sharper than FXAA at a little more cost.",
              "Suaviza los bordes dentados. MSAA cuesta más GPU (sobre todo a alta resolución); FXAA es ligero; SMAA es más nítido que FXAA y cuesta algo más.",
              "Suaviza as bordas serrilhadas. MSAA custa mais GPU (sobretudo em alta resolução); FXAA é leve; SMAA é mais nítido que FXAA e custa um pouco mais."}},
            {"sharpen", {"Sharpening", "Nitidez", "Nitidez"}, Kind::Slider,
             {No, {"Low", "Baja", "Baixa"}, {"Medium", "Media", "Média"}, {"High", "Alta", "Alta"}}, 0,
             {"Adaptive sharpening of the final picture, without halos.",
              "Realce adaptativo de la imagen final, sin halos.",
              "Realce adaptativo da imagem final, sem halos."}},
            {"framegen", {"Frame generation (LSFG)", "Generación de fotogramas (LSFG)", "Geração de quadros (LSFG)"}, Kind::Slider,
             {No, same("60 FPS (30 x2)"), same("90 FPS (45 x2)"), same("120 FPS (60 x2)")}, 0, // v242: 120 (60 x2) back (removed in v173s)
             {"Lossless Scaling frame generation with your own copy. When the game falls below the rate, doubles the real FPS.",
              "La generación de fotogramas de Lossless Scaling con tu copia. Si el juego baja de la tasa, duplica los FPS reales.",
              "A geração de quadros do Lossless Scaling com a sua cópia. Se o jogo cair abaixo da taxa, dobra os FPS reais."},
             2, {"Only works if the display is set up for a 90 or 120 Hz output.",
                 "Solo funciona si la pantalla está configurada para una salida de 90 o 120 Hz.",
                 "Só funciona se a tela estiver configurada para uma saída de 90 ou 120 Hz."}},
            {"fgquality", {"Frame generation quality", "Calidad de la generación", "Qualidade da geração"}, Kind::Slider,
             {{"Performance", "Rendimiento", "Desempenho"}, {"Balanced", "Equilibrada", "Equilibrada"}, {"Quality", "Calidad", "Qualidade"}}, 0,
             {"Resolution of the motion estimate: higher looks better and costs more GPU.",
              "Resolución con la que se estima el movimiento: más alta se ve mejor y cuesta más GPU.",
              "Resolução da estimativa de movimento: mais alta fica melhor e custa mais GPU."}},
            {"fgperf", {"Frame generation performance mode", "Modo rendimiento de la generación", "Modo desempenho da geração"}, Kind::Choice,
             {Yes, No}, 0,
             {"Lossless Scaling's lighter network (as Cemu-nx, on by default): less GPU, a little less precise.",
              "La red más ligera de Lossless Scaling (como Cemu-nx, activado por defecto): menos GPU, algo menos precisa.",
              "A rede mais leve do Lossless Scaling (como o Cemu-nx, ativado por padrão): menos GPU, um pouco menos precisa."}},
            {"aniso", {"Anisotropic filtering", "Filtrado anisotrópico", "Filtragem anisotrópica"}, Kind::Slider,
             {No, same("2x"), same("4x"), same("8x"), same("16x")}, 0,
             {"Sharper ground and walls at an angle. Off: as on PS2.",
              "Suelo y paredes más nítidos en ángulo. No: como en PS2.",
              "Chão e paredes mais nítidos em ângulo. Não: como no PS2."}},
            {"texdetail", {"Texture detail", "Detalle de texturas", "Detalhe das texturas"}, Kind::Slider,
             {same("PS2"), {"High", "Alto", "Alto"}, {"Maximum", "Máximo", "Máximo"}}, 0,
             {"Sharper textures in the distance (finer mipmaps). May shimmer a little more.",
              "Texturas más nítidas a lo lejos (mipmaps más finos). Puede parpadear algo más.",
              "Texturas mais nítidas ao longe (mipmaps mais finos). Pode cintilar um pouco mais."}},
            {"drawdist", {"Detail distance", "Distancia de detalle", "Distância de detalhe"}, Kind::Slider,
             {same("1x"), same("1.5x"), same("2x"), same("3x")}, 0, // v173s: was 1x / 1.25x / 1.5x
             {"Models keep their full detail farther away (textures a little too). 1x: as on PS2. More GPU and CPU.",
              "Los modelos mantienen su detalle a más distancia (las texturas un poco también). 1x: como en PS2. Más GPU y CPU.",
              "Os modelos mantêm o detalhe a mais distância (as texturas um pouco também). 1x: como no PS2. Mais GPU e CPU."}},
            {"texpack", {"HD textures (Panda Venom)", "Texturas HD (Panda Venom)", "Texturas HD (Panda Venom)"}, Kind::Choice, {No, Yes}, 0,
             {"The Panda Venom pack (sd:/switch/celosia_nx/textures/pandavenom). Uses more memory.",
              "El pack Panda Venom (sd:/switch/celosia_nx/textures/pandavenom). Usa más memoria.",
              "O pacote Panda Venom (sd:/switch/celosia_nx/textures/pandavenom). Usa mais memória."}},
            // v191 (the user's request): the PS2's effects redrawn on deko3d (sky bloom, motion blur, heat haze and
            // water ripple, glow, depth of field, water reflection and refraction, the sky / background fog image)
            // as one option; and the RTX-like lighting (ambient occlusion, bounced light, screen-space reflections).
            {"ps2fx", {"PS2 effects", "Efectos PS2", "Efeitos PS2"}, Kind::Choice, {Yes, No}, 0,
             {"Sky bloom, motion blur, heat haze, glow, depth of field, water reflections and refraction, sky and fog (as on PS2).",
              "Bloom del cielo, desenfoque de movimiento, calima, resplandor, profundidad de campo, reflejos y refracción del agua, cielo y niebla (como en PS2).",
              "Bloom do céu, desfoque de movimento, calor, brilho, profundidade de campo, reflexos e refração da água, céu e névoa (como no PS2)."}},
            // v225 (the user's request): "Sophisticated graphics" = every new effect in one option (key kept: "lighting"):
            // the advanced lighting (occlusion, bounce, screen reflections), soft cut-out edges, detailed character
            // shadows, light shafts (very intense) and reduced colour banding; colour grading, CRT and the foliage's
            // anisotropy stay options of their own. Separate effects shows each part. A red note when on.
            {"lighting", {"Sophisticated graphics", "Gráficos sofisticados", "Gráficos sofisticados"}, Kind::Choice, {No, Yes}, 0,
             {"Ambient occlusion, bounced light, screen reflections, soft cut-out edges, detailed character shadows, very intense light shafts and less colour banding. Costs GPU.",
              "Oclusión ambiental, luz rebotada, reflejos en pantalla, bordes suaves en recortes, sombras de personajes detalladas, rayos de luz muy intensos y menos bandas de color. Cuesta GPU.",
              "Oclusão ambiente, luz refletida, reflexos na tela, bordas suaves nos recortes, sombras de personagens detalhadas, raios de luz muito intensos e menos faixas de cor. Custa GPU."},
             1, {"Turning these effects on needs overclocking or dynamic resolution on.",
                 "Activar estos efectos requiere overclock o la resolución dinámica activada.",
                 "Ativar estes efeitos requer overclock ou a resolução dinâmica ativada."}},
            // v210 (the user's request): each effect on its own (shown with Menu > "Separate effects" on, instead of
            // "PS2 effects" and "Advanced lighting").
            {"fx_bloom", {"Sky bloom", "Bloom del cielo", "Bloom do céu"}, Kind::Choice, {Yes, No}, 0, {"The bright glow of the sky and the light.", "El resplandor del cielo y de la luz.", "O brilho do céu e da luz."}},
            {"fx_mblur", {"Motion blur", "Desenfoque de movimiento", "Desfoque de movimento"}, Kind::Choice, {Yes, No}, 0, {"The blur when the camera turns fast.", "El desenfoque cuando la cámara gira rápido.", "O desfoque quando a câmera gira rápido."}},
            {"fx_haze", {"Heat haze", "Calima", "Ondulação de calor"}, Kind::Choice, {Yes, No}, 0, {"The air that ripples (heat, underwater).", "El aire que ondula (calor, bajo el agua).", "O ar que ondula (calor, debaixo da água)."}},
            {"fx_glow", {"Glow", "Resplandor", "Brilho"}, Kind::Choice, {Yes, No}, 0, {"The soft halo around bright things.", "El halo suave alrededor de lo brillante.", "O halo suave em volta do que brilha."}},
            {"fx_dof", {"Depth of field", "Profundidad de campo", "Profundidade de campo"}, Kind::Choice, {Yes, No}, 0, {"The far scenery out of focus.", "El paisaje lejano desenfocado.", "A paisagem distante desfocada."}},
            {"fx_refl", {"Water reflections", "Reflejos del agua", "Reflexos da água"}, Kind::Choice, {Yes, No}, 0, {"The world mirrored in the water.", "El mundo reflejado en el agua.", "O mundo refletido na água."}},
            {"fx_refr", {"Water refraction", "Refracción del agua", "Refração da água"}, Kind::Choice, {Yes, No}, 0, {"What is under the water seen through it.", "Lo que hay bajo el agua visto a través de ella.", "O que está sob a água visto através dela."}},
            {"fx_sky", {"Sky and fog", "Cielo y niebla", "Céu e névoa"}, Kind::Choice, {Yes, No}, 0, {"The far scenery fading into the sky (the PS2's fog).", "El paisaje lejano que se funde con el cielo (la niebla de la PS2).", "A paisagem distante que se funde com o céu (a névoa do PS2)."}},
            {"lt_ao", {"Ambient occlusion", "Oclusión ambiental", "Oclusão ambiente"}, Kind::Choice, {No, Yes}, 0, {"Soft shadows in corners and under things. Costs GPU.", "Sombras suaves en rincones y bajo los objetos. Cuesta GPU.", "Sombras suaves em cantos e sob os objetos. Custa GPU."}},
            {"lt_bounce", {"Bounced light", "Luz rebotada", "Luz refletida"}, Kind::Choice, {No, Yes}, 0, {"Light and colour bouncing off nearby surfaces. Costs GPU.", "La luz y el color que rebotan en superficies cercanas. Cuesta GPU.", "A luz e a cor que refletem em superfícies próximas. Custa GPU."}},
            {"lt_ssr", {"Screen reflections", "Reflejos en pantalla", "Reflexos na tela"}, Kind::Choice, {No, Yes}, 0, {"Shiny surfaces reflect what is on screen. Costs GPU.", "Las superficies brillantes reflejan lo que hay en pantalla. Cuesta GPU.", "As superfícies brilhantes refletem o que está na tela. Custa GPU."}},
            {"shadows", {"Shadows", "Sombras", "Sombras"}, Kind::Choice,
             {{"Soft (PS2)", "Suaves (PS2)", "Suaves (PS2)"}, {"Hard", "Duras", "Duras"}, No}, 0,
             {"Soft: as on PS2 (costs more GPU).", "Suaves: como en PS2 (cuesta más GPU).", "Suaves: como no PS2 (custa mais GPU)."}},
            {"bodyshadows", {"Character shadows", "Sombras de personajes", "Sombras de personagens"}, Kind::Choice, {Yes, No}, 0,
             {"Wander, Agro and the colossi on the ground.", "Wander, Agro y los colosos sobre el suelo.",
              "Wander, Agro e os colossos no chão."}},
            // v211 (the user's picks: quality options)
            {"grade", {"Colour grading", "Corrección de color", "Correção de cor"}, Kind::Choice,
             {same("PS2"), {"Cinematic", "Cinemático", "Cinematográfico"}, {"Vivid", "Vivo", "Vivo"}}, 0,
             {"PS2: the original colours. Cinematic: richer contrast, warm light, softer shadows. Vivid: stronger colours.",
              "PS2: los colores originales. Cinemático: más contraste, luz cálida, sombras más suaves. Vivo: colores más intensos.",
              "PS2: as cores originais. Cinematográfico: mais contraste, luz quente, sombras mais suaves. Vivo: cores mais intensas."}},
            {"a2c", {"Soft cut-out edges", "Bordes suaves en recortes", "Bordas suaves nos recortes"}, Kind::Choice, {No, Yes}, 0,
             {"Smooth edges on leaves, grass, hair and the colossi's fur. Needs MSAA.",
              "Bordes suaves en hojas, hierba, pelo y el pelaje de los colosos. Necesita MSAA.",
              "Bordas suaves em folhas, grama, cabelo e na pelagem dos colossos. Precisa de MSAA."}},
            // v224 (the user's choice: an option): anisotropic filtering on cut-out foliage (leaves and branches with gaps);
            // off saves ~5 FPS of the forest's minimum (16 -> 21), the ground and walls keep it. On by default (as before).
            {"anisofol", {"Anisotropic filtering on foliage", "Filtrado anisotrópico en follaje", "Filtragem anisotrópica na folhagem"}, Kind::Choice, {No, Yes}, 1,
             {"Leaves and branches with gaps also get the anisotropic filtering. Off: faster in forests; leaves seen edge-on a little softer.",
              "Hojas y ramas con huecos también reciben el filtrado anisotrópico. No: más rápido en bosques; hojas vistas de canto algo más suaves.",
              "Folhas e galhos com vãos também recebem a filtragem anisotrópica. Não: mais rápido em florestas; folhas vistas de lado um pouco mais suaves."}},
            {"sharpshadows", {"Detailed character shadows", "Sombras de personajes detalladas", "Sombras de personagens detalhadas"}, Kind::Choice, {No, Yes}, 0,
             {"Soft shadows that keep the shape of legs, arms and hair. Needs soft shadows.",
              "Sombras suaves que conservan la forma de piernas, brazos y pelo. Necesita sombras suaves.",
              "Sombras suaves que mantêm a forma de pernas, braços e cabelo. Precisa de sombras suaves."}},
            {"shafts", {"Light shafts", "Rayos de luz", "Raios de luz"}, Kind::Choice,
             {same("PS2"), {"Intense", "Intensos", "Intensos"}, {"Very intense", "Muy intensos", "Muito intensos"}}, 0,
             {"The sun's shafts through the trees and the clouds, and the shrines' glows, brighter.",
              "Los rayos de sol entre árboles y nubes, y los brillos de los santuarios, más intensos.",
              "Os raios de sol entre árvores e nuvens, e os brilhos dos santuários, mais intensos."}},
            {"deband", {"Reduce colour banding", "Reducir bandas de color", "Reduzir faixas de cor"}, Kind::Choice, {No, Yes}, 0,
             {"A very fine dither: smooth gradients in the sky and the fog.",
              "Un tramado muy fino: degradados suaves en el cielo y la niebla.",
              "Um pontilhado muito fino: degradês suaves no céu e na névoa."}},
            // v195 (the user's request): a CRT television look as the last pass (deko3d crt.frag.glsl).
            {"crt", {"CRT filter", "Filtro CRT", "Filtro CRT"}, Kind::Choice,
             {No, {"Light", "Suave", "Suave"}, {"Strong", "Fuerte", "Forte"}}, 0,
             {"Scanlines, phosphor mask and a slightly curved screen, like an old TV. Replaces FXAA and sharpening.",
              "Líneas de barrido, máscara de fósforo y pantalla algo curva, como una TV antigua. Sustituye al FXAA y al enfoque.",
              "Linhas de varredura, máscara de fósforo e tela levemente curva, como uma TV antiga. Substitui o FXAA e a nitidez."}},
            {"adddiscard", {"Skip empty additive light", "Descartar luz aditiva vacía", "Descartar luz aditiva vazia"}, Kind::Choice,
             {Yes, No}, 0,
             {"Same final colour; saves GPU on glows.", "Mismo color final; ahorra GPU en destellos.",
              "Mesma cor final; economiza GPU em brilhos."}},
        }},
        // v170: cheats (the NTSC-U disc's known codes, data writes only: sotc_cheats.cpp), each on its own, hot.
        {{"Cheats", "Trucos", "Truques"}, {
            {"cheat_health", {"Infinite health", "Vida infinita", "Vida infinita"}, Kind::Choice, {No, Yes}, 0,
             {"Wander's health stays full.",
              "La vida de Wander se mantiene al máximo.",
              "A vida de Wander fica sempre cheia."}},
            {"cheat_grip", {"Infinite grip", "Agarre infinito", "Agarre infinito"}, Kind::Choice, {No, Yes}, 0,
             {"The grip gauge never runs out.",
              "El indicador de agarre nunca se agota.",
              "O medidor de agarre nunca acaba."}},
            {"cheat_items", {"All items", "Todos los objetos", "Todos os itens"}, Kind::Choice, {No, Yes}, 0,
             {"Every item unlocked and equipped (masks, cloaks, arrows, maps).",
              "Todos los objetos desbloqueados y equipados (máscaras, capas, flechas, mapas).",
              "Todos os itens desbloqueados e equipados (máscaras, capas, flechas, mapas)."}},
            {"cheat_c15", {"Story skip to colossus 15", "Saltar historia al coloso 15", "Pular história até o colosso 15"}, Kind::Choice, {No, Yes}, 0,
             {"With this on, press R1 + Down in the game: the story jumps ahead, colossus 15 becomes the next one (the earlier ones count as beaten).",
              "Con esto activado, pulsa R1 + abajo en el juego: la historia avanza y el coloso 15 pasa a ser el siguiente (los anteriores cuentan como derrotados).",
              "Com isto ativado, aperte R1 + baixo no jogo: a história avança e o colosso 15 passa a ser o próximo (os anteriores contam como derrotados)."}},
            {"cheat_c16", {"Story skip to colossus 16", "Saltar historia al coloso 16", "Pular história até o colosso 16"}, Kind::Choice, {No, Yes}, 0,
             {"With this on, press R1 + Left in the game: the story jumps ahead, colossus 16 becomes the next one (the earlier ones count as beaten).",
              "Con esto activado, pulsa R1 + izquierda en el juego: la historia avanza y el coloso 16 pasa a ser el siguiente (los anteriores cuentan como derrotados).",
              "Com isto ativado, aperte R1 + esquerda no jogo: a história avança e o colosso 16 passa a ser o próximo (os anteriores contam como derrotados)."}},
            // v209 (the user's picks): the colossi with half their health (each hit on a weak point counts twice).
            {"cheat_bosshalf", {"Colossi with half health", "Colosos con mitad de vida", "Colossos com metade da vida"}, Kind::Choice, {No, Yes}, 0,
             {"Each stab on a weak point does twice the damage.",
              "Cada estocada en un punto débil hace el doble de daño.",
              "Cada golpe num ponto fraco causa o dobro de dano."}},
            // v211: Agro twice as fast (his motion's play speed)
            {"cheat_agro2", {"Agro x2 speed", "Agro x2 de velocidad", "Agro com 2x de velocidade"}, Kind::Choice, {No, Yes}, 0,
             {"Agro gallops twice as fast.", "Agro galopa al doble de velocidad.", "Agro galopa com o dobro da velocidade."}},
            // v212 (the user's request): slow motion dropped (v210/v211 did not slow the game; sotc_extras.cpp keeps it off).
            {"cheat_equip", {"All items equipped", "Todos los objetos equipados", "Todos os itens equipados"}, Kind::Choice, {No, Yes}, 0,
             {"Every item unlocked and worn at once.",
              "Todos los objetos desbloqueados y puestos a la vez.",
              "Todos os itens desbloqueados e usados ao mesmo tempo."}},
        }},
        // v192: extras (the user's request): new ways to play.
        {{"Extras", "Extras", "Extras"}, {
            {"hard", {"Hard mode", "Modo difícil", "Modo difícil"}, Kind::Choice, {No, Yes}, 0,
             {"Half health, grip spent 1.16x faster, 30% less damage to the colossi, health refills slower.",
              "Mitad de vida, el agarre se gasta 1,16 veces más rápido, 30 % menos daño a los colosos, la vida se recupera más lento.",
              "Metade da vida, o agarre gasta 1,16 vez mais rápido, 30 % menos dano aos colossos, a vida recupera mais devagar."}},
            // v208 (the user's request): first person taken out of the menu again (decomp_firstperson197.cpp kept, off).
            // v209 (the user's picks): one hit.
            {"onehit", {"One hit", "Un golpe", "Um golpe"}, Kind::Choice, {No, Yes}, 0,
             {"Any damage kills Wander.", "Cualquier daño mata a Wander.", "Qualquer dano mata Wander."}},
            // v212: Agro comes at once
            {"agronear", {"Agro always near", "Agro siempre a tu lado", "Agro sempre ao seu lado"}, Kind::Choice, {No, Yes}, 0,
             {"Whistle and Agro appears a few steps from Wander, wherever he was.",
              "Silba y Agro aparece a unos pasos de Wander, esté donde esté.",
              "Assobie e Agro aparece a poucos passos de Wander, onde quer que esteja."}},
            // v212: mirror mode
            {"mirror", {"Mirror mode", "Modo espejo", "Modo espelho"}, Kind::Choice, {No, Yes}, 0,
             {"The whole world mirrored left to right (the controls too). The menus and the HUD stay as they are.",
              "Todo el mundo reflejado de izquierda a derecha (los controles también). Los menús y el HUD no cambian.",
              "O mundo inteiro espelhado da esquerda para a direita (os controles também). Os menus e o HUD não mudam."}},
        }},
        {{"States", "Estados", "Estados"}, {
            {"slot", {"Slot", "Ranura", "Slot"}, Kind::Choice, {same("1"), same("2"), same("3")}, 0,
             {"Kept on the SD card.", "Se guardan en la SD.", "Ficam no cartão SD."}},
            {"save", {"Save state", "Guardar estado", "Salvar estado"}, Kind::Action, {}, 0,
             {"Saves the whole game to the SD (memory card saves untouched).",
              "Guarda todo el juego en la SD (no toca las partidas de la tarjeta).",
              "Salva o jogo inteiro no SD (não mexe nos saves do cartão)."}},
            {"load", {"Load state", "Cargar estado", "Carregar estado"}, Kind::Action, {}, 0,
             {"Returns to the state saved in this slot.", "Vuelve al estado guardado en esta ranura.",
              "Volta ao estado salvo neste slot."}},
        }},
        {{"Menu", "Menú", "Menu"}, {
            // v172: photo mode (sotc_native.cpp photoFrame).
            {"photo", {"Photo mode", "Modo foto", "Modo foto"}, Kind::Action, {}, 0,
             {"Freezes the game without the HUD, free camera: left stick moves, right stick looks, A up, B down, ZR faster, ZL slower, L / R tilt, X resets, Y photo (SD: /switch/celosia_nx/Modo foto), + back.",
              "Congela el juego sin el HUD, cámara libre: stick izquierdo mueve, derecho mira, A sube, B baja, ZR rápido, ZL lento, L / R inclinan, X reinicia, Y foto (SD: /switch/celosia_nx/Modo foto), + vuelve.",
              "Congela o jogo sem o HUD, câmera livre: analógico esquerdo move, direito olha, A sobe, B desce, ZR rápido, ZL lento, L / R inclinam, X reinicia, Y foto (SD: /switch/celosia_nx/Modo foto), + volta."}},
            // v189: a profile for handheld and another for docked (the Graphics tab shows both); docking or undocking
            // switches to the mode's profile at once.
            // v210 (the user's request): the PS2 effects and the advanced lighting split into their parts in Graphics.
            {"fxsplit", {"Separate effects", "Separar efectos", "Separar efeitos"}, Kind::Choice, {No, Yes}, 0,
             {"Graphics shows each PS2 effect and each part of the sophisticated graphics as its own option.",
              "Gráficos muestra cada efecto de PS2 y cada parte de los gráficos sofisticados como una opción propia.",
              "Gráficos mostra cada efeito do PS2 e cada parte dos gráficos sofisticados como uma opção própria."}},
            {"modeprofiles", {"Separate profiles per mode", "Perfiles separados por modo", "Perfis separados por modo"}, Kind::Choice, {No, Yes}, 0,
             {"One profile for handheld and another for docked, each with its own preset and advanced graphics (Graphics tab). Docking or undocking the console switches profile at once.",
              "Un perfil para portátil y otro para dock, cada uno con su perfil y sus gráficos avanzados (pestaña Gráficos). Al poner o quitar la consola del dock cambia de perfil al momento.",
              "Um perfil para portátil e outro para o dock, cada um com seu perfil e seus gráficos avançados (aba Gráficos). Ao colocar ou tirar o console do dock o perfil muda na hora."}},
            {"lang", {"Language", "Idioma", "Idioma"}, Kind::Choice,
             {{"Console", "Consola", "Console"}, same("English"), same("Español"), same("Português (BR)"), same("Français"), same("Deutsch"),
              same("Italiano")}, 0,
             {"Console: the Switch's language (English if it is not one of these).",
              "Consola: el idioma de la Switch (inglés si no es uno de estos).",
              "Console: o idioma do Switch (inglês se não for um destes)."}},
            // v193: the game's own text in the European disc's languages (sotc_lang.cpp, LANG.PAK).
            {"gamelang", {"Game language", "Idioma del juego", "Idioma do jogo"}, Kind::Choice,
             {{"Same as the menu", "Como el menú", "Como o menu"}, same("English"), same("Français"), same("Deutsch"), same("Español"),
              same("Italiano")}, 0,
             {"The game's own text and menus, from the European disc. Same as the menu: the menu's language (English for Portuguese). Each part changes the next time it loads (area, menu, scene); restart the game to change everything at once.",
              "Los textos y menús del propio juego, del disco europeo. Como el menú: el idioma del menú (inglés para portugués). Cada parte cambia la próxima vez que se carga (zona, menú, escena); reinicia el juego para cambiarlo todo de una vez.",
              "Os textos e menus do próprio jogo, do disco europeu. Como o menu: o idioma do menu (inglês para português). Cada parte muda na próxima vez que carrega (área, menu, cena); reinicie o jogo para mudar tudo de uma vez."}},
            // v173r: the face buttons as the Switch's layout (the game only; the menu and photo mode keep theirs).
            {"swapbuttons", {"Switch button layout", "Distribución de botones de Switch", "Layout de botões do Switch"}, Kind::Choice, {No, Yes}, 0,
             {"Swaps A with B and X with Y in the game (confirm on A, as on the Switch). The menu and photo mode keep their buttons.",
              "Intercambia A con B y X con Y en el juego (confirmar con A, como en la Switch). El menú y el modo foto conservan sus botones.",
              "Troca A com B e X com Y no jogo (confirmar com A, como no Switch). O menu e o modo foto mantêm seus botões."}},
            // v196 (the user's request): the camera's axes inverted, each on its own.
            {"invertx", {"Invert camera X axis", "Invertir eje X de la cámara", "Inverter eixo X da câmera"}, Kind::Choice, {No, Yes}, 0,
             {"Right stick left / right turns the camera the other way.",
              "Stick derecho izquierda / derecha gira la cámara al revés.",
              "Analógico direito esquerda / direita gira a câmera ao contrário."}},
            {"inverty", {"Invert camera Y axis", "Invertir eje Y de la cámara", "Inverter eixo Y da câmera"}, Kind::Choice, {No, Yes}, 0,
             {"Right stick up / down moves the camera the other way.",
              "Stick derecho arriba / abajo mueve la cámara al revés.",
              "Analógico direito cima / baixo move a câmera ao contrário."}},
            // v170: the 4-core boost (manual; only with a forwarder made with 4 cores): the helper threads on core 3.
            {"boost4", {"4-core boost", "Boost de 4 núcleos", "Boost de 4 núcleos"}, Kind::Choice, {No, Yes}, 0,
             {"Moves the helper threads (models, textures, disc, audio, logs, presentation) to the fourth core.",
              "Mueve los hilos auxiliares (modelos, texturas, disco, audio, registros, presentación) al cuarto núcleo.",
              "Move as threads auxiliares (modelos, texturas, disco, áudio, registros, apresentação) para o quarto núcleo."},
             0,
             {"Only usable if the forwarder was created with 4 cores.",
              "Solo se puede usar si el forwarder se creó con 4 núcleos.",
              "Só pode ser usado se o forwarder foi criado com 4 núcleos."}},
            {"savecfg", {"Save settings", "Guardar configuración", "Salvar configurações"}, Kind::Action, {}, 0,
             {"Writes every setting to the SD now (also done when the menu closes); kept across restarts.",
              "Guarda ya todos los ajustes en la SD (también al cerrar el menú); se mantienen al reiniciar.",
              "Grava agora todos os ajustes no SD (também ao fechar o menu); ficam após reiniciar."}},
        }},
    };
}

Item *find(const char *key)
{
    for (auto &t : tabs)
        for (auto &i : t.items)
            if (!std::strcmp(i.key, key)) return &i;
    return nullptr;
}
int value(const char *key)
{
    const Item *i = find(key);
    return i ? i->value : 0;
}

// ---- v189: per-mode profiles --------------------------------------------------------------------
bool profilesOn() { return value("modeprofiles") == 1; }
std::string dockKey(const char *key) { return std::string(key) + "_d"; }
bool isDockKey(const char *key)
{
    const size_t n = std::strlen(key);
    return n > 2 && key[n - 2] == '_' && key[n - 1] == 'd';
}
std::string baseKey(const char *key) { return isDockKey(key) ? std::string(key, std::strlen(key) - 2) : std::string(key); }
// A graphics option's value in the profile in use: the docked copy while profiles are on and the console is docked.
int gv(const char *key)
{
    if (profilesOn() && settings().docked.load(std::memory_order_relaxed))
        if (const Item *i = find(dockKey(key).c_str())) return i->value;
    return value(key);
}
// v225: the options grouped into "Sophisticated graphics" besides the lighting's parts (lt_*).
bool sophisticatedPart(const char *base)
{
    return !std::strcmp(base, "a2c") || !std::strcmp(base, "sharpshadows") || !std::strcmp(base, "shafts") || !std::strcmp(base, "deband");
}
// The row is drawn and reachable: the docked profile only while profiles are on, each "Advanced graphics" group's
// options only while it is open, and with profiles on each profile shows its own mode's resolution only.
bool shown(const Item &i)
{
    const bool on = profilesOn();
    if (i.dock && !on) return false;
    if (i.advanced && !(i.dock ? advancedDockOpen : advancedOpen)) return false;
    if (on && (!std::strcmp(i.key, "resdocked") || !std::strcmp(i.key, "reshandheld_d"))) return false;
    { // v210: the effects one by one, or the two grouped options
        const std::string base = baseKey(i.key);
        // v225: and the parts of "Sophisticated graphics" (soft edges, detailed shadows, light shafts, debanding)
        const bool part = !base.compare(0, 3, "fx_") || !base.compare(0, 3, "lt_") || sophisticatedPart(base.c_str()),
                   group = base == "ps2fx" || base == "lighting";
        const bool split = value("fxsplit") == 1;
        if ((part && !split) || (group && split)) return false;
    }
    return true;
}
const char *labelOf(const Item &i) { return profilesOn() && i.altLabel.en ? tr(i.altLabel) : tr(i.label); }

// The console's language as the menu's: Spanish (Spain, Latin America), Portuguese (both), else English.
int systemLanguage()
{
    static int cached = -1;
    if (cached < 0) {
        cached = 0;
        u64 code = 0;
        SetLanguage lang = SetLanguage_ENUS;
        if (R_SUCCEEDED(setInitialize())) {
            if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &lang))) {
                if (lang == SetLanguage_ES || lang == SetLanguage_ES419) cached = 1;
                else if (lang == SetLanguage_PT || lang == SetLanguage_PTBR) cached = 2;
                else if (lang == SetLanguage_FR || lang == SetLanguage_FRCA) cached = 3; // v193b
                else if (lang == SetLanguage_DE) cached = 4;
                else if (lang == SetLanguage_IT) cached = 5;
            }
            setExit();
        }
    }
    return cached;
}

void apply()
{
    auto &s = settings();
    // v189: the graphics options through gv (the docked profile's copy while profiles are on and docked); the
    // resolutions are each read from their own mode's profile (the renderer picks the mode's height).
    static const int caps[3] = {30, 45, 60};
    s.fpsCap = caps[std::clamp(gv("fps"), 0, 2)];
    s.swapInterval = s.fpsCap.load() == 30 ? 2 : 1;
    s.addDiscard = gv("adddiscard") == 0;
    s.anisotropy = 1 << std::clamp(gv("aniso"), 0, 4);
    static const int handheld[3] = {448, 540, 720}, docked[3] = {720, 900, 1080};
    s.handheldHeight = handheld[std::clamp(value("reshandheld"), 0, 2)];
    s.dockedHeight = docked[std::clamp(value(profilesOn() ? "resdocked_d" : "resdocked"), 0, 2)];
    s.upscaleFilter = std::clamp(gv("upscale"), 0, 2); // v226: 2 = FSR 1
    {
        // v194: the menu's choice (No, FXAA, SMAA, MSAA 2x, MSAA 4x, MSAA 4x + FXAA, MSAA 4x + SMAA) as the renderer's
        // antiAliasing (0 none, 1 FXAA, 2 MSAA 2x, 3 MSAA 4x, 4 MSAA 4x + FXAA) and SMAA on top.
        static const int renderer[7] = {0, 1, 0, 2, 3, 4, 3};
        const int aa = std::clamp(gv("aa"), 0, 6);
        s.antiAliasing = renderer[aa];
        s.smaa = aa == 2 || aa == 6;
    }
    s.sharpen = std::clamp(gv("sharpen"), 0, 3);
    s.textureDetail = std::clamp(gv("texdetail"), 0, 2);
    // v168: the texture pack follows the setting read at start only (the user's rule: a restart applies it).
    static const bool packAtStart = value("texpack") == 1;
    s.texturePack = packAtStart;
    s.drawDistance = std::clamp(gv("drawdist"), 0, 3);
    {
        static const int least[4] = {0, 80, 70, 60}; // v170: off, Quality, Balanced, Performance (not the preset's)
        s.drsMinPercent = least[std::clamp(gv("drsmode"), 0, 3)];
    }
    s.colourGrade = std::clamp(gv("grade"), 0, 2); // v211
    s.contrast = std::clamp(value("contrast"), 0, 6) - 3; // v226: -3 .. +3 (index 3 = original); v235: one setting for both modes
    s.foliageAniso = gv("anisofol") == 1; // v224
    // v225: debanding, soft edges, detailed shadows and light shafts are parts of "Sophisticated graphics" (below)
    s.crt = std::clamp(gv("crt"), 0, 2); // v195
    s.frameGen = std::clamp(gv("framegen"), 0, 3); // v242: 3 = 120 (60 x2)
    s.frameGenQuality = std::clamp(gv("fgquality"), 0, 2);
    s.frameGenPerformance = gv("fgperf") == 0; // v173m
    s.shadows = gv("shadows") != 2;
    s.softShadows = gv("shadows") == 0;
    s.bodyShadows = gv("bodyshadows") == 0;
    // v191: one option for the PS2's effects; the RTX-like lighting.
    if (value("fxsplit") == 1) { // v210: each effect its own option (on = 0 for the PS2's, 1 for the lighting's)
        s.bloom = gv("fx_bloom") == 0; s.motionBlur = gv("fx_mblur") == 0; s.heatHaze = gv("fx_haze") == 0; s.glow = gv("fx_glow") == 0;
        s.depthOfField = gv("fx_dof") == 0; s.reflections = gv("fx_refl") == 0; s.refraction = gv("fx_refr") == 0; s.skyImage = gv("fx_sky") == 0;
        s.lightAO = gv("lt_ao") == 1; s.lightBounce = gv("lt_bounce") == 1; s.lightSSR = gv("lt_ssr") == 1;
        s.lighting = s.lightAO.load() || s.lightBounce.load() || s.lightSSR.load();
        s.deband = gv("deband") == 1; s.alphaCoverage = gv("a2c") == 1; // v225: each its own option
        s.sharpShadows = gv("sharpshadows") == 1; s.lightShafts = std::clamp(gv("shafts"), 0, 2);
    } else {
        const bool ps2 = gv("ps2fx") == 0;
        s.bloom = ps2; s.skyImage = ps2; s.motionBlur = ps2; s.heatHaze = ps2; s.glow = ps2; s.depthOfField = ps2;
        s.reflections = ps2; s.refraction = ps2;
        s.lighting = gv("lighting") == 1;
        s.lightAO = s.lightBounce = s.lightSSR = true;
        // v225: "Sophisticated graphics" turns the other new effects on with the lighting (light shafts very intense)
        const bool rich = s.lighting.load();
        s.deband = rich; s.alphaCoverage = rich; s.sharpShadows = rich; s.lightShafts = rich ? 2 : 0;
    }
    s.sigilPs2 = true; // v189: always (the menu option removed)
    s.boost4 = value("boost4") == 1 && fourCores;
    s.swapFaceButtons = value("swapbuttons") == 1;
    s.invertCameraX = value("invertx") == 1; // v196
    s.invertCameraY = value("inverty") == 1;
    // v173s (the user's request): the GPU at 460.8 MHz while the frame generation, the HD textures (as loaded)
    // or the PS3 quality preset is on, each enough on its own; 384 MHz otherwise (main.cpp's watchdog).
    s.gpuBoost = s.frameGen.load() > 0 || s.texturePack.load() || gv("preset") == 4 || gv("preset") == 5; // v225: remaster too
    {
        static const char *const cheatKeys[] = {"cheat_health", "cheat_grip", "cheat_items", "cheat_c15", "cheat_c16", "cheat_equip"};
        uint32_t mask = 0;
        for (int i = 0; i < 6; ++i)
            mask |= value(cheatKeys[i]) == 1 ? 1u << i : 0u;
        s.cheats = value("hard") == 1 ? 0u : mask; // v194: none in hard mode
    }
    s.hardMode = value("hard") == 1; // v192
    s.fov = std::clamp(value("fov"), 0, 6); // v209
    s.aspect43 = value("aspect") == 1;
    s.oneHit = value("onehit") == 1;
    s.mirror = value("mirror") == 1; // v212
    s.agroNear = value("agronear") == 1;
    s.bossHalf = value("hard") != 1 && value("cheat_bosshalf") == 1; // (no cheats in hard mode, as v194)
    s.slowMotion = false; // v212: dropped (the user's request)
    s.agroFast = value("hard") != 1 && value("cheat_agro2") == 1; // v211
    s.firstPerson = false; // v208: first person not in the menu any more (v197-v207)
    s.fpEye = 1;
    const int lang = value("lang");
    language = lang == 0 ? systemLanguage() : lang - 1;
    {
        // v193/v193b: the game's language (sotc_lang's order: English, French, German, Spanish, Italian); "Same as the
        // menu" follows the menu's (English for Portuguese, which the European disc has not).
        static const int fromMenu[6] = {0, 3, 0, 1, 2, 4}; // en es pt fr de it
        const int g = value("gamelang");
        s.gameLanguage = g >= 1 ? g - 1 : fromMenu[language >= 0 && language < 6 ? language : 0];
    }
}

extern "C" void celosia_states_install();

// v97: the save-state hook goes in here, the first thing either entry (the input poll or the
// frame) runs; v94-v96 installed it in celosia_menu_frame after the input poll had loaded.
void load()
{
    celosia_states_install();
    detectFolders();
    build();
    for (const char *k : {"framegen", "fgquality", "fgperf"}) if (Item *i = find(k)) i->lock = 1;
    if (Item *i = find("texpack")) i->lock = 2;
    if (Item *i = find("boost4")) i->lock = 3;
    for (const char *k : {"cheat_health", "cheat_grip", "cheat_items", "cheat_c15", "cheat_c16", "cheat_equip", "cheat_bosshalf", "cheat_slowmo", "cheat_agro2"}) if (Item *i = find(k)) i->lock = 4; // v194 (v209/v210: + half health, slow motion)
    if (Item *i = find("hard")) i->lock = 5;
    for (auto &t : tabs) {
        if (std::strcmp(t.name.en, "Graphics")) continue;
        std::stable_partition(t.items.begin(), t.items.end(),
                              [](const Item &i) { return std::strcmp(i.key, "framegen") && std::strcmp(i.key, "fgquality") && std::strcmp(i.key, "fgperf"); });
        for (auto &i : t.items)
            i.advanced = std::strcmp(i.key, "preset") && std::strcmp(i.key, "advanced") && std::strcmp(i.key, "framegen") &&
                         std::strcmp(i.key, "fgquality") && std::strcmp(i.key, "fgperf") && std::strcmp(i.key, "fov") && std::strcmp(i.key, "aspect") && std::strcmp(i.key, "contrast");
    }
    // v225: no list shortened without the pack (change() passes PS3 quality and remaster over instead)
    // v189: the docked profile: a copy of every graphics option (key + "_d", its lock and value), after the
    // handheld ones; the HD textures stay one option for both (they apply at a restart only).
    {
        static std::deque<std::string> store; // the copies' keys and labels (built once)
        const auto keep = [](std::string s) { store.push_back(std::move(s)); return store.back().c_str(); };
        static const Text dockSuffix{" (docked)", " (dock)", " (dock)"};
        for (auto &t : tabs) {
            if (std::strcmp(t.name.en, "Graphics")) continue;
            std::vector<Item> copies;
            for (const auto &i : t.items) {
                if (!std::strcmp(i.key, "texpack") || !std::strcmp(i.key, "fov") || !std::strcmp(i.key, "aspect") || !std::strcmp(i.key, "contrast")) continue; // (v209: one setting; v235 contrast)
                Item c = i;
                c.key = keep(dockKey(i.key));
                c.dock = true;
                c.altLabel = {nullptr, nullptr, nullptr};
                if (!c.advanced) // the rows outside the group (preset, its group's entry, frame generation) say "(dock)"
                    c.label = {keep(std::string(i.label.en) + dockSuffix.en), keep(std::string(i.label.es) + dockSuffix.es),
                               keep(std::string(i.label.pt) + dockSuffix.pt)};
                copies.push_back(std::move(c));
            }
            t.items.insert(t.items.end(), copies.begin(), copies.end());
        }
        // with profiles on, the handheld profile's rows outside the group say "(handheld)"
        static const Text handSuffix{" (handheld)", " (portátil)", " (portátil)"};
        for (auto &t : tabs)
            if (!std::strcmp(t.name.en, "Graphics"))
                for (auto &i : t.items)
                    if (!i.dock && !i.advanced && std::strcmp(i.key, "texpack") && std::strcmp(i.key, "fov") && std::strcmp(i.key, "aspect") && std::strcmp(i.key, "contrast"))
                        i.altLabel = {keep(std::string(i.label.en) + handSuffix.en), keep(std::string(i.label.es) + handSuffix.es),
                                      keep(std::string(i.label.pt) + handSuffix.pt)};
        // frame generation's three rows with a short name in both profiles (the long one plus the mode reaches the slider)
        struct Short { const char *key; Text name; };
        static const Short shorts[] = {
            {"framegen", {"LSFG", "LSFG", "LSFG"}},
            {"fgquality", {"LSFG quality", "Calidad LSFG", "Qualidade LSFG"}},
            {"fgperf", {"LSFG performance mode", "Modo rendimiento LSFG", "Modo desempenho LSFG"}}};
        for (const auto &s : shorts) {
            if (Item *h = find(s.key))
                h->altLabel = {keep(std::string(s.name.en) + handSuffix.en), keep(std::string(s.name.es) + handSuffix.es),
                               keep(std::string(s.name.pt) + handSuffix.pt)};
            if (Item *d = find(dockKey(s.key).c_str()))
                d->label = {keep(std::string(s.name.en) + dockSuffix.en), keep(std::string(s.name.es) + dockSuffix.es),
                            keep(std::string(s.name.pt) + dockSuffix.pt)};
        }
    }
    std::fprintf(stderr, "[menu] lsfg folder %s, texture pack %s, 4 cores %s\n", lsfgFound ? "found" : "missing", packFound ? "found" : "missing",
                 fourCores ? "yes" : "no");
    if (FILE *f = std::fopen(ConfigPath, "r")) {
        char line[128];
        while (std::fgets(line, sizeof(line), f)) {
            char key[32];
            int v = 0;
            // key=value (v149); the older "tab.item=value" lines are left out (the defaults hold).
            // v170a: keys with digits and '_' too (cheat_health, boost4: v170 read none of them).
            if (std::sscanf(line, "%31[a-z0-9_]=%d", key, &v) == 2 && !std::strcmp(key, "hardlock")) hardLocked = v != 0; // v194
            else if (std::sscanf(line, "%31[a-z0-9_]=%d", key, &v) == 2 && !std::strcmp(key, "aa194")) aaNewIndices = v != 0;
            else if (std::sscanf(line, "%31[a-z0-9_]=%d", key, &v) == 2)
                if (Item *i = find(key); i && !i->values.empty()) {
                    i->value = std::clamp(v, 0, int(i->values.size()) - 1);
                    if (i->dock) dockProfileSaved = true; // v189
                }
        }
        std::fclose(f);
    }
    // v189: no docked profile saved yet: it starts as the handheld one.
    if (!dockProfileSaved)
        for (auto &t : tabs)
            for (auto &i : t.items)
                if (i.dock)
                    if (const Item *h = find(baseKey(i.key).c_str())) i.value = h->value;
    if (!aaNewIndices) // v194: SMAA put at index 2: the older choices from MSAA 2x on move one place up
        for (const char *k : {"aa", "aa_d"})
            if (Item *i = find(k); i && i->value >= 2) i->value = std::min(i->value + 1, int(i->values.size()) - 1);
    aaNewIndices = true;
    if (value("hard") != 1) hardLocked = false; // v194
    hardSavesSeen = settings().memcardSaves.load(std::memory_order_relaxed);
    for (auto &t : tabs) for (auto &i : t.items) if (locked(i) && i.lock != 5) i.value = 0; // off without its files (v194: the cheats in hard mode)
    // v189: the mode known before the first apply (the renderer sets it every frame; ReverseNX-RT may change it there).
    settings().docked = appletGetOperationMode() == AppletOperationMode_Console;
    apply();
    loaded = true;
}

bool save()
{
    FILE *f = std::fopen(ConfigPath, "w");
    if (!f)
        return false;
    bool ok = true;
    // v189: the docked profile written once profiles have been turned on (until then it follows the handheld one).
    for (const auto &t : tabs)
        for (const auto &i : t.items)
            if (!i.values.empty() && (!i.dock || dockProfileSaved))
                ok = std::fprintf(f, "%s=%d\n", i.key, i.value) > 0 && ok;
    ok = std::fprintf(f, "hardlock=%d\n", hardLocked ? 1 : 0) > 0 && ok; // v194
    ok = std::fprintf(f, "aa194=1\n") > 0 && ok;
    return std::fclose(f) == 0 && ok;
}

void say(const std::string &text)
{
    status = text;
    statusUntil = nowNs() + 4000000000ull;
}

bool suppress = false; // after the combo / closing / photo mode: the game sees nothing until all is released
void activate()
{
    const Item &item = tabs[tab].items[row];
    if (item.kind != Kind::Action)
        return;
    if (!std::strcmp(item.key, "advanced")) { advancedOpen = !advancedOpen; return; } // v171
    if (!std::strcmp(item.key, "advanced_d")) { advancedDockOpen = !advancedDockOpen; return; } // v189
    if (!std::strcmp(item.key, "photo")) { open = false; save(); suppress = true; settings().photoResult = 0; settings().photoMode = 1; return; } // v172
    if (!std::strcmp(item.key, "savecfg")) {
        say(save() ? tr({"Settings saved.", "Configuración guardada.", "Configurações salvas."})
                   : tr({"Could not write to the SD card.", "No se pudo escribir en la SD.", "Não foi possível gravar no cartão SD."}));
        return;
    }
    const int slot = value("slot") + 1;
    settings().stateResult = 0;
    if (!std::strcmp(item.key, "save")) {
        settings().saveRequest = slot;
        say(std::string(tr({"Saving state ", "Guardando estado ", "Salvando estado "})) + std::to_string(slot) + "...");
    } else {
        settings().loadRequest = slot;
        say(std::string(tr({"Loading state ", "Cargando estado ", "Carregando estado "})) + std::to_string(slot) + "...");
    }
}

// v168: the presets' values (key, value per preset 1..6); keys not listed are left alone.
// v225 (the user's request): 5 "Remaster mode" (everything on: the sophisticated graphics and the HD textures),
// 6 "PS2 graphics" (everything as on PS2, original resolution, soft CRT filter, 4:3); PS3 quality no longer turns
// the sophisticated graphics on.
struct PresetValue { const char *key; int v[6]; };
const PresetValue Presets[] = {
    //               Rend Bal Cal PS3 Remaster PS2   (fps: 0 = 30, 1 = 45, 2 = 60)
    {"fps",         {2, 1, 0, 0, 0, -1}},
    {"reshandheld", {0, 1, 2, 2, 2, 0}}, // PS2: Original (448 lines)
    {"resdocked",   {0, 1, 2, 2, 2, 0}}, // PS2: 720p (the dock's least)
    {"upscale",     {1, 1, 1, 1, 2, 0}}, // v226: remaster FSR 1
    // v171: Calidad = each slider at its middle (MSAA 2x, medium sharpening, 4x, high, 1x); Calidad PS3 = all max.
    {"aa",          {0, 0, 3, 5, 6, 0}}, // v194: indices after SMAA's (MSAA 2x, MSAA 4x + FXAA as before); remaster MSAA 4x + SMAA
    {"sharpen",     {0, 0, 2, 3, 3, 0}},
    {"aniso",       {2, 3, 4, 4, 4, 0}}, // v194 (the user's request): Rendimiento 4x, Balanceado 8x, Calidad 16x
    {"texdetail",   {0, 0, 1, 2, 2, 0}},
    {"drawdist",    {0, 0, 0, 3, 3, 0}}, // v173s: PS3 quality = all max (3x)
    {"texpack",     {-1, -1, -1, 1, 1, 0}}, // v194: PS3 quality / remaster on, PS2 graphics off (one setting for both modes)
    {"ps2fx",       {0, 0, 0, 0, 0, 0}}, // v191: every preset had the bloom and the sky on
    {"lighting",    {0, 0, 0, 0, 1, 0}}, // v225: the sophisticated graphics: remaster only
    {"fx_bloom", {0, 0, 0, 0, 0, 0}}, {"fx_mblur", {0, 0, 0, 0, 0, 0}}, {"fx_haze", {0, 0, 0, 0, 0, 0}}, {"fx_glow", {0, 0, 0, 0, 0, 0}}, // v210: as ps2fx
    {"fx_dof", {0, 0, 0, 0, 0, 0}}, {"fx_refl", {0, 0, 0, 0, 0, 0}}, {"fx_refr", {0, 0, 0, 0, 0, 0}}, {"fx_sky", {0, 0, 0, 0, 0, 0}},
    {"lt_ao", {0, 0, 0, 0, 1, 0}}, {"lt_bounce", {0, 0, 0, 0, 1, 0}}, {"lt_ssr", {0, 0, 0, 0, 1, 0}}, // v210: as lighting
    {"shadows",     {1, 1, 0, 0, 0, 0}},
    {"bodyshadows", {0, 0, 0, 0, 0, 0}},
    {"deband",      {0, 0, 0, 0, 1, 0}}, // v225: a part of the sophisticated graphics (as lighting); was {0, 1, 1, 1}
    {"a2c", {0, 0, 0, 0, 1, 0}}, {"sharpshadows", {0, 0, 0, 0, 1, 0}}, {"shafts", {0, 0, 0, 0, 2, 0}}, // v225: as lighting
    {"anisofol",    {-1, -1, -1, -1, 1, -1}},
    // v176: PS3 quality the dynamic resolution on; v226 (the user's pick): Balanced (least 70 %) instead of Performance
    // (60 %) for PS3 quality and remaster; PS2 graphics off; others leave it.
    {"drsmode",     {-1, -1, -1, 2, 2, 0}},
    // v225: PS2 graphics: original colours, soft CRT filter, 4:3, original field of view; remaster: no CRT, 16:9.
    {"grade",       {-1, -1, -1, -1, -1, 0}},
    {"contrast",    {-1, -1, -1, -1, -1, 3}}, // v226: PS2 graphics: the original contrast (index 3)
    {"crt",         {-1, -1, -1, -1, 0, 1}},
    {"aspect",      {-1, -1, -1, -1, 0, 1}},
    {"fov",         {-1, -1, -1, -1, -1, 2}},
};
// v189: `dock` sets the docked profile's copies (the HD textures are one option for both).
void applyPreset(int preset, bool dock)
{
    if (preset < 1 || preset > 6) return;
    for (const auto &p : Presets) {
        // the HD textures, the field of view and the aspect are one setting for both modes (v225: fov, aspect)
        const bool shared = !std::strcmp(p.key, "texpack") || !std::strcmp(p.key, "fov") || !std::strcmp(p.key, "aspect") || !std::strcmp(p.key, "contrast"); // v235: contrast
        Item *i = dock && !shared ? find(dockKey(p.key).c_str()) : find(p.key);
        if (i && !i->values.empty() && !locked(*i) && p.v[preset - 1] >= 0)
            i->value = std::clamp(p.v[preset - 1], 0, int(i->values.size()) - 1);
    }
}
bool presetKey(const char *key)
{
    for (const auto &p : Presets)
        if (!std::strcmp(p.key, key)) return true;
    return false;
}

void change(int delta)
{
    Item &item = tabs[tab].items[row];
    if (item.values.empty() || locked(item))
        return;
    const int n = int(item.values.size());
    // Sliders stop at their ends; lists wrap around.
    if (item.kind == Kind::Slider) item.value = std::clamp(item.value + delta, 0, n - 1);
    else item.value = (item.value + delta + n) % n;
    // v225: without the texture pack's folder the presets that need it (PS3 quality, remaster) are passed over
    // (before: PS3 quality removed from the list, which would shift the presets after it).
    if (!packFound && baseKey(item.key) == "preset")
        while (item.value == 4 || item.value == 5) item.value = (item.value + (delta < 0 ? -1 : 1) + n) % n;
    // v194: hard mode turned on: the cheats off, and it stays on until the game is saved (written at once).
    if (!std::strcmp(item.key, "hard") && item.value == 1) {
        for (auto &t : tabs)
            for (auto &i : t.items)
                if (i.lock == 4) i.value = 0;
        hardLocked = true;
        hardSavesSeen = settings().memcardSaves.load(std::memory_order_relaxed);
        apply();
        save();
        return;
    }
    const std::string base = baseKey(item.key);
    if (base == "preset") applyPreset(item.value, item.dock);
    else if (presetKey(base.c_str())) if (Item *p = find(item.dock ? "preset_d" : "preset")) p->value = 0;
    // v210: "Separate effects" turned on: each part starts as its group is (each profile its own).
    if (!std::strcmp(item.key, "fxsplit") && item.value == 1) {
        for (auto &t : tabs)
            for (auto &i : t.items) {
                const std::string b = baseKey(i.key), suffix = i.dock ? "_d" : "";
                if (!b.compare(0, 3, "fx_")) { if (const Item *g = find(("ps2fx" + suffix).c_str())) i.value = g->value; }
                else if (!b.compare(0, 3, "lt_") || sophisticatedPart(b.c_str())) { // v225: the parts of "Sophisticated graphics"
                    if (const Item *g = find(("lighting" + suffix).c_str())) i.value = b == "shafts" ? (g->value ? 2 : 0) : g->value;
                }
            }
    }
    // v189: profiles turned on for the first time: the docked profile starts as the handheld one.
    if (!std::strcmp(item.key, "modeprofiles") && item.value == 1 && !dockProfileSaved) {
        for (auto &t : tabs)
            for (auto &i : t.items)
                if (i.dock)
                    if (const Item *h = find(baseKey(i.key).c_str())) i.value = h->value;
        dockProfileSaved = true;
    }
    apply();
}

// ---- input --------------------------------------------------------------------------------
uint64_t previous = 0;
uint64_t repeatAt = 0;
// (suppress, declared above activate: after the combo / closing: the game sees nothing until all is released
uint64_t minusAt = 0, plusAt = 0, minusTapUntil = 0, plusTapUntil = 0;
constexpr uint64_t HoldNs = 90000000ull, TapNs = 120000000ull;

void navigate(uint64_t pressed, uint64_t held, uint64_t now)
{
    constexpr uint64_t Dirs = HidNpadButton_AnyUp | HidNpadButton_AnyDown | HidNpadButton_AnyLeft | HidNpadButton_AnyRight;
    uint64_t act = pressed;
    if (held & Dirs) {
        if (pressed & Dirs)
            repeatAt = now + 400000000ull;
        else if (now >= repeatAt) {
            act |= held & Dirs;
            repeatAt = now + 120000000ull;
        }
    }
    const int items = int(tabs[tab].items.size());
    if (act & HidNpadButton_L) { tab = (tab + int(tabs.size()) - 1) % int(tabs.size()); row = 0; }
    if (act & HidNpadButton_R) { tab = (tab + 1) % int(tabs.size()); row = 0; }
    // v171: the rows of a closed "Advanced graphics" group are skipped.
    const auto shownRow = [&](int r) { return shown(tabs[tab].items[r]); }; // v189: both profiles' groups
    if (act & HidNpadButton_AnyUp) do row = (row + items - 1) % items; while (!shownRow(row));
    if (act & HidNpadButton_AnyDown) do row = (row + 1) % items; while (!shownRow(row));
    const bool toggle = isToggle(tabs[tab].items[row]);
    if ((act & HidNpadButton_AnyLeft) && !toggle) change(-1);
    if ((act & HidNpadButton_AnyRight) && !toggle) change(1);
    if (act & HidNpadButton_A) {
        if (tabs[tab].items[row].kind == Kind::Action) activate();
        else change(1);
    }
    if (act & HidNpadButton_B) { open = false; save(); suppress = true; }
}
}

uint64_t celosiaMenuBetween = 0;
// Called by pollSwitchInput with this poll's buttons and sticks; leaves what the game may see.
void celosiaMenuInput(uint64_t &buttons, std::array<float, 4> &sticks)
{
    std::lock_guard guard(lock);
    if (!loaded)
        load();
    const uint64_t now = nowNs();
    // v169: presses that began and ended between two polls (HID's history) count as pressed now.
    const uint64_t pressed = (buttons | celosiaMenuBetween) & ~previous;
    previous = buttons;
    const bool combo = (buttons & HidNpadButton_Minus) && (buttons & HidNpadButton_Plus) &&
                       ((pressed & HidNpadButton_Minus) || (pressed & HidNpadButton_Plus));
    // v172 photo mode: A a photo, B (or the menu combo) back to the game; the game sees nothing meanwhile.
    if (settings().photoMode.load(std::memory_order_acquire) != 0 && !open) {
        // v173 free camera: the pad goes to the camera (sotc_native photoFrame) once the menu's press is released.
        settings().photoLX = suppress ? 0.0f : sticks[0]; settings().photoLY = suppress ? 0.0f : sticks[1];
        settings().photoRX = suppress ? 0.0f : sticks[2]; settings().photoRY = suppress ? 0.0f : sticks[3];
        settings().photoButtons = suppress ? 0u : buttons;
        if (!suppress) {
            if (pressed & HidNpadButton_Y) settings().photoShot = 1;
            if (pressed & HidNpadButton_X) settings().photoReset = 1;
            if ((pressed & HidNpadButton_Plus) || combo) { settings().photoMode = 0; suppress = true; }
        } else if (!buttons) suppress = false;
        settings().menuOpen = false;
        buttons = 0;
        sticks.fill(0);
        return;
    }
    if (combo) {
        open = !open;
        if (!open) save();
        suppress = true;
        minusAt = plusAt = minusTapUntil = plusTapUntil = 0;
    } else if (open) {
        navigate(pressed, buttons, now);
    }
    settings().menuOpen = open;
    if (open || suppress) {
        if (suppress && !open && !buttons)
            suppress = false;
        buttons = 0;
        sticks.fill(0);
        return;
    }
    // A lone Minus / Plus reaches the game after a short hold (or as a short tap once released),
    // so the first button of the combo never opens the game's own map or menu.
    auto gate = [&](uint64_t bit, uint64_t &at, uint64_t &tapUntil) {
        if (buttons & bit) {
            if (!at) at = now;
            if (now - at < HoldNs) buttons &= ~bit;
        } else {
            if (at && now - at < HoldNs) tapUntil = now + TapNs;
            at = 0;
            if (now < tapUntil) buttons |= bit;
        }
    };
    gate(HidNpadButton_Minus, minusAt, minusTapUntil);
    gate(HidNpadButton_Plus, plusAt, plusTapUntil);
}

// ---- drawing ------------------------------------------------------------------------------
namespace {
struct Glyph { int x, y, w; };
std::array<Glyph, 224> glyphs{};
bool glyphsReady = false;
std::vector<native_renderer::Vertex> rects, text, title; // v171: title (TitleTexture)

void prepareFont()
{
    if (!glyphsReady) {
        int line = 0, x = 1, test = 1;
        for (unsigned i = 0; i < glyphs.size(); ++i) {
            const int w = kDefaultFontWidths[i];
            glyphs[i] = {x, 1 + line * 11, w};
            test += w + 1;
            if (test >= 128) { ++line; x = 2 + w; test = x; glyphs[i] = {1, 1 + line * 11, w}; }
            else x = test;
        }
        glyphsReady = true;
    }
    if (!native_renderer::hasTexture(FontTexture)) {
        std::vector<uint8_t> rgba(128 * 128 * 4);
        for (unsigned i = 0; i < 128 * 128; ++i) {
            const bool on = (kDefaultFontBits[i / 32] & (1u << (i % 32))) != 0;
            rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = on ? 0x80 : 0;
        }
        native_renderer::uploadTexture(FontTexture, 128, 128, rgba.data(), 1);
    }
    if (!native_renderer::hasTexture(TitleTexture)) {
        std::vector<uint8_t> rgba(size_t(kTitleW) * kTitleH * 4);
        for (size_t i = 0; i < size_t(kTitleW) * kTitleH; ++i) {
            rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = uint8_t((unsigned(kTitleBits[i]) * 128 + 127) / 255);
        }
        native_renderer::uploadTexture(TitleTexture, kTitleW, kTitleH, rgba.data(), 1);
    }
}

// v149: the font holds Latin-1 (32..255); the texts are UTF-8. A two-byte sequence of U+0080..U+00FF
// gives its Latin-1 code, anything else outside ASCII a '?'.
unsigned nextChar(const unsigned char *&p)
{
    const unsigned c = *p++;
    if (c < 0x80) return c >= 32 ? c : '?';
    if ((c & 0xE0u) == 0xC0u && (*p & 0xC0u) == 0x80u) {
        const unsigned code = ((c & 0x1Fu) << 6) | (*p++ & 0x3Fu);
        return code >= 160 && code <= 255 ? code : '?';
    }
    while ((*p & 0xC0u) == 0x80u) ++p;
    return '?';
}

uint8_t half(uint8_t v) { return uint8_t((unsigned(v) * 128 + 127) / 255); }

void quad(std::vector<native_renderer::Vertex> &out, float x, float y, float w, float h, float u0, float v0, float u1, float v1,
          uint8_t r, uint8_t g, uint8_t b, uint8_t a, bool textured)
{
    const float xs[4] = {x, x + w, x + w, x}, ys[4] = {y, y, y + h, y + h};
    const float us[4] = {u0, u1, u1, u0}, vs[4] = {v0, v0, v1, v1};
    for (int corner : {0, 1, 2, 0, 2, 3}) {
        native_renderer::Vertex v{};
        v.x = xs[corner] / 640.0f - 1.0f;
        v.y = 1.0f - ys[corner] / 360.0f;
        v.u = us[corner];
        v.v = vs[corner];
        v.r = textured ? half(r) : r;
        v.g = textured ? half(g) : g;
        v.b = textured ? half(b) : b;
        v.a = half(a);
        out.push_back(v);
    }
}

void rect(float x, float y, float w, float h, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    quad(rects, x, y, w, h, 0, 0, 1, 1, r, g, b, a, false);
}

float measure(const char *s, float scale)
{
    float w = 0;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p;)
        w += (kDefaultFontWidths[nextChar(p) - 32] + 1) * scale;
    return w;
}

void print(const char *s, float x, float y, float scale, uint8_t r = 240, uint8_t g = 240, uint8_t b = 240)
{
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p;) {
        const unsigned c = nextChar(p);
        const Glyph &gl = glyphs[c - 32];
        if (c != ' ')
            quad(text, x, y, gl.w * scale, 10 * scale, gl.x / 128.0f, gl.y / 128.0f, (gl.x + gl.w) / 128.0f, (gl.y + 10) / 128.0f,
                 r, g, b, 255, true);
        x += (gl.w + 1) * scale;
    }
}

// v176: a text broken into lines no wider than maxW (at this scale), at the spaces.
std::vector<std::string> wrapLines(const char *text, float scale, float maxW)
{
    std::vector<std::string> lines;
    std::string line, word;
    auto flushWord = [&] {
        if (word.empty()) return;
        const std::string tryLine = line.empty() ? word : line + " " + word;
        if (!line.empty() && measure(tryLine.c_str(), scale) > maxW) { lines.push_back(line); line = word; }
        else line = tryLine;
        word.clear();
    };
    for (const char *p = text; *p; ++p) {
        if (*p == ' ') flushWord();
        else word += *p;
    }
    flushWord();
    if (!line.empty() || lines.empty()) lines.push_back(line);
    return lines;
}
constexpr float WrapLineH = 16.0f; // 10 px glyphs at 1.5 plus a gap

void submit()
{
    constexpr float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (!rects.empty()) {
        native_renderer::uploadMesh(MenuId | 1u, rects.data(), uint32_t(rects.size()), true);
        native_renderer::DrawState state;
        state.screen = true; state.noDepthWrite = true; state.clamp = 3; state.order = 0x7FFF0000u;
        native_renderer::draw(MenuId | 1u, identity, state);
    }
    if (!text.empty()) {
        native_renderer::uploadMesh(MenuId | 2u, text.data(), uint32_t(text.size()), true);
        native_renderer::DrawState state;
        state.screen = true; state.noDepthWrite = true; state.clamp = 3; state.order = 0x7FFF0001u;
        state.texture = FontTexture;
        native_renderer::draw(MenuId | 2u, identity, state);
    }
    if (!title.empty()) {
        native_renderer::uploadMesh(MenuId | 3u, title.data(), uint32_t(title.size()), true);
        native_renderer::DrawState state;
        state.screen = true; state.noDepthWrite = true; state.clamp = 3; state.order = 0x7FFF0002u;
        state.texture = TitleTexture;
        native_renderer::draw(MenuId | 3u, identity, state);
    }
    rects.clear();
    text.clear();
    title.clear();
}

// A slider: a track with a stop per value, the chosen one filled, its name to the right.
void drawSlider(const Item &item, float right, float y, bool selected)
{
    const int n = int(item.values.size());
    const char *name = tr(item.values[item.value]);
    const float nameW = std::max(measure(name, 2.0f), 64.0f);
    const float trackW = 220, x1 = right - nameW - 24, x0 = x1 - trackW;
    rect(x0, y + 12, trackW, 6, 60, 60, 60, 255);
    rect(x0, y + 12, trackW * float(item.value) / float(std::max(n - 1, 1)), 6, 200, 200, 200, 255);
    for (int i = 0; i < n; ++i) {
        const float cx = x0 + trackW * float(i) / float(std::max(n - 1, 1));
        const bool on = i == item.value;
        rect(cx - (on ? 7 : 4), y + 15 - (on ? 9 : 5), on ? 14 : 8, on ? 18 : 10, on ? 255 : 130, on ? 255 : 130,
             on ? 255 : 130, 255);
    }
    if (locked(item)) print(name, right - measure(name, 2.0f), y + 4, 2.0f, 120, 120, 130);
    else print(name, right - measure(name, 2.0f), y + 4, 2.0f, selected ? 255 : 235, selected ? 255 : 235, selected ? 255 : 235);
}
// v171: a small switch (a short track, a small dot at its right end when on, at its left when off).
void drawToggle(const Item &item, float right, float y, bool selected)
{
    const bool on = toggleOn(item), dim = locked(item);
    const float w = 34, h = 16, x = right - w, top = y + 7, dot = 10;
    const uint8_t track = dim ? 45 : on ? 185 : 70;
    rect(x, top, w, h, track, track, track, 255);
    const uint8_t knob = dim ? 90 : on ? 255 : (selected ? 170 : 140);
    rect(on ? x + w - dot - 3 : x + 3, top + (h - dot) / 2, dot, dot, knob, knob, knob, 255);
}

void drawMenu()
{
    const float x0 = 60, y0 = 50, w = 900, rowH = 40;
    const Tab &t = tabs[tab];
    const Item &current = t.items[row];
    // v168: the texture pack (its own option, or the PS3 quality preset that sets it) applies after a restart:
    // red while the chosen value differs from the one the game started with.
    static const Text restartNote{"Requires restarting the game to apply the change.",
        "Requiere reiniciar el juego para aplicar el cambio.", "Requer reiniciar o jogo para aplicar a mudança."};
    const bool packChanged = (value("texpack") == 1) != settings().texturePack.load(std::memory_order_relaxed);
    const bool restart = packChanged && (!std::strcmp(current.key, "texpack") ||
                                         ((!std::strcmp(current.key, "preset") || !std::strcmp(current.key, "preset_d")) &&
                                          current.value >= 4 && current.value <= 6)); // v225: remaster and PS2 graphics set them too
    static const Text lsfgNote{"Only usable if you have the folder with the Lossless Scaling files (/switch/celosia_nx/lsfg).",
        "Solo se puede usar si tienes la carpeta con los archivos de Lossless (/switch/celosia_nx/lsfg).",
        "Só pode ser usado se você tiver a pasta com os arquivos do Lossless (/switch/celosia_nx/lsfg)."},
        packNote{"Needs the Panda Venom texture pack in /switch/celosia_nx/textures/pandavenom to work.",
        "Necesitas el paquete de texturas Panda Venom en /switch/celosia_nx/textures/pandavenom para que funcione.",
        "Precisa do pacote de texturas Panda Venom em /switch/celosia_nx/textures/pandavenom para funcionar."},
        hardCheatNote{"Not available while hard mode is on.", "No disponible con el modo difícil activado.",
        "Indisponível com o modo difícil ativado."},
        hardLockNote{"Hard mode stays on until you save the game.", "El modo difícil no se puede desactivar hasta guardar la partida.",
        "O modo difícil não pode ser desativado até salvar o jogo."};
    const bool lockedNow = locked(current);
    const bool warning = lockedNow || restart || (current.warnFrom >= 0 && current.value >= current.warnFrom);
    // v150: at most VisibleRows rows shown; the list scrolls to keep the selected one in view.
    constexpr int VisibleRows = 10;
    std::vector<int> vis; // v171: the rows shown (a closed "Advanced graphics" group hides its options)
    for (int i = 0; i < int(t.items.size()); ++i)
        if (shown(t.items[i])) vis.push_back(i); // v189: both profiles' groups
    const int vrow = int(std::find(vis.begin(), vis.end(), row) - vis.begin());
    const int count = int(vis.size()), shown = std::min(count, VisibleRows);
    static int first = 0;
    first = std::clamp(first, std::max(0, vrow - shown + 1), std::min(vrow, std::max(0, count - shown)));
    // v176: the help and the red note wrapped to the panel; the panel grows by their extra lines.
    const char *helpText = tr(current.valueHelp.empty() ? current.help : current.valueHelp[std::clamp(current.value, 0, int(current.valueHelp.size()) - 1)]);
    const char *warnText = warning ? tr(lockedNow ? (current.lock == 1 ? lsfgNote : current.lock == 2 ? packNote : current.lock == 4 ? hardCheatNote : current.lock == 5 ? hardLockNote : current.warn) : restart ? restartNote : current.warn) : "";
    const std::vector<std::string> helpLines = wrapLines(helpText, 1.5f, w - 48), warnLines = wrapLines(warnText, 1.5f, w - 48);
    const float extra = WrapLineH * float(helpLines.size() - 1) + (warning ? WrapLineH * float(warnLines.size() - 1) : 0.0f);
    const float h = 150 + rowH * float(shown) + 70 + (warning ? 24 : 0) + extra;
    rect(x0, y0, w, h, 8, 8, 8, 235);
    rect(x0, y0, w, 52, 38, 38, 38, 245);
    // v171: the title in Cinzel (title_font.inc, drawn at half its size).
    quad(title, x0 + 18, y0 + 12, kTitleTextW * 0.5f, kTitleTextH * 0.5f, 0.0f, float(kTitleTextTop) / kTitleH,
         float(kTitleTextW) / kTitleW, float(kTitleTextTop + kTitleTextH) / kTitleH, 255, 255, 255, 255, true);
    {   // v151: the mode in use (console or ReverseNX-RT) and the scene's size.
        static const Text docked{"Docked", "Dock", "Dock"}, handheld{"Handheld", "Portátil", "Portátil"};
        const auto &live = celosia::live::settings();
        char mode[64];
        std::snprintf(mode, sizeof(mode), "%s  %ux%u", tr(live.docked.load(std::memory_order_relaxed) ? docked : handheld),
            unsigned(live.renderWidthNow.load(std::memory_order_relaxed)), unsigned(live.renderHeightNow.load(std::memory_order_relaxed)));
        print(mode, x0 + w - 20 - measure(mode, 2.0f), y0 + 17, 2.0f, 200, 200, 200);
    }
    // Tabs
    float tx = x0 + 20;
    for (int i = 0; i < int(tabs.size()); ++i) {
        const char *name = tr(tabs[i].name);
        const float tw = measure(name, 2.0f) + 24;
        if (i == tab) rect(tx, y0 + 64, tw, 32, 105, 105, 105, 255);
        else rect(tx, y0 + 64, tw, 32, 28, 28, 28, 255);
        print(name, tx + 12, y0 + 70, 2.0f, i == tab ? 255 : 170, i == tab ? 255 : 170, i == tab ? 255 : 170);
        tx += tw + 8;
    }
    // Items
    float y = y0 + 112;
    if (first > 0) print("^", x0 + w - 30, y0 + 100, 1.5f, 200, 200, 200);
    for (int k = first; k < first + shown; ++k) {
        const int i = vis[k];
        const Item &item = t.items[i];
        if (i == row) rect(x0 + 10, y - 4, w - 20, rowH - 4, 64, 64, 64, 255);
        print(labelOf(item), x0 + 24 + (item.advanced ? 18 : 0), y + 4, 2.0f); // v171: the group's options indented
        const float right = x0 + w - 24;
        if (item.kind == Kind::Slider) {
            drawSlider(item, right, y, i == row);
        } else if (isToggle(item)) {
            drawToggle(item, right, y, i == row);
        } else if (item.kind == Kind::Choice) {
            char v[96];
            std::snprintf(v, sizeof(v), locked(item) ? "%s" : "<  %s  >", tr(item.values[item.value]));
            if (locked(item)) print(v, right - measure(v, 2.0f), y + 4, 2.0f, 120, 120, 130);
            else print(v, right - measure(v, 2.0f), y + 4, 2.0f, 235, 235, 235);
        } else if (!std::strcmp(item.key, "advanced") || !std::strcmp(item.key, "advanced_d")) {
            static const Text showT{"Show  [A]", "Mostrar  [A]", "Mostrar  [A]"}, hideT{"Hide  [A]", "Ocultar  [A]", "Ocultar  [A]"};
            const char *v = tr((item.dock ? advancedDockOpen : advancedOpen) ? hideT : showT);
            print(v, right - measure(v, 2.0f), y + 4, 2.0f, 210, 210, 210);
        } else {
            print("[A]", right - measure("[A]", 2.0f), y + 4, 2.0f, 210, 210, 210);
        }
        y += rowH;
    }
    if (first + shown < count) print("v", x0 + w - 30, y - 10, 1.5f, 200, 200, 200);
    // Help, the red note of the chosen value, status and footer
    for (size_t l = 0; l < helpLines.size(); ++l)
        print(helpLines[l].c_str(), x0 + 24, y + 6 + WrapLineH * float(l), 1.5f, 180, 180, 180);
    y += WrapLineH * float(helpLines.size() - 1);
    if (warning) {
        y += 24;
        for (size_t l = 0; l < warnLines.size(); ++l)
            print(warnLines[l].c_str(), x0 + 24, y + 6 + WrapLineH * float(l), 1.5f, 255, 70, 70);
        y += WrapLineH * float(warnLines.size() - 1);
    }
    if (nowNs() < statusUntil)
        print(status.c_str(), x0 + 24, y + 30, 2.0f, 140, 255, 160);
    else if (std::strncmp(current.key, "f", 1) == 0 && baseKey(current.key) != "fps" && settings().frameGenState.load(std::memory_order_relaxed)) {
        static const Text missing{"LSFG shaders not found on the SD card (/switch/celosia_nx/lsfg).",
            "No se encuentran los shaders de LSFG en la SD (/switch/celosia_nx/lsfg).",
            "Shaders do LSFG não encontrados no cartão SD (/switch/celosia_nx/lsfg)."},
            memory{"Not enough GPU memory for frame generation here.",
            "No hay memoria de GPU para la generación de fotogramas aquí.",
            "Sem memória de GPU para a geração de quadros aqui."};
        print(tr(settings().frameGenState.load() == 1 ? missing : memory), x0 + 24, y + 30, 1.5f, 255, 220, 120);
    }
    else if (baseKey(current.key) == "aa" && settings().msaaFailed.load(std::memory_order_relaxed)) {
        static const Text failed{"Not enough GPU memory for this MSAA here: drawn without it.",
            "No hay memoria de GPU para este MSAA aquí: se dibuja sin él.",
            "Sem memória de GPU para este MSAA aqui: desenhado sem ele."};
        print(tr(failed), x0 + 24, y + 30, 1.5f, 255, 220, 120);
    }
    rect(x0, y0 + h - 34, w, 34, 24, 24, 24, 245);
    print(tr({"L/R tab   Up/Down option   Left/Right change   A accept   B close",
              "L/R pestaña   Arriba/Abajo opción   Izq/Der cambiar   A aceptar   B cerrar",
              "L/R aba   Cima/Baixo opção   Esq/Dir mudar   A aceitar   B fechar"}),
          x0 + 16, y0 + h - 26, 1.5f, 200, 200, 200);
}
}

// The game thread, once per native frame before endFrame.

extern "C" void celosia_menu_frame()
{
    std::lock_guard guard(lock);
    if (!loaded)
        load();
    // Save state results from the game side.
    const int result = settings().stateResult.exchange(0);
    if (result == 1) say(tr({"State saved.", "Estado guardado.", "Estado salvo."}));
    else if (result == 2) say(tr({"State loaded.", "Estado cargado.", "Estado carregado."}));
    else if (result == -2) say(tr({"Empty slot.", "Ranura vacía.", "Slot vazio."}));
    else if (result == -3) say(tr({"The state is not valid for this version.", "El estado no es válido para esta versión.",
                                   "O estado não é válido para esta versão."}));
    else if (result == -5) say(tr({"Not now (the game is reading the disc).", "Ahora no se puede (el juego está leyendo el disco).",
                                   "Agora não dá (o jogo está lendo o disco)."}));
    else if (result == -11) say(tr({"Could not write to the SD card.", "No se pudo escribir en la SD.",
                                    "Não foi possível gravar no cartão SD."}));
    else if (result < 0) say(std::string(tr({"Failed (code ", "No se pudo (código ", "Falhou (código "})) + std::to_string(result) + ").");
    // v172 photo mode: what it saved, once back in the game.
    if (settings().photoMode.load(std::memory_order_acquire) == 0) {
        const int photos = settings().photoResult.exchange(0);
        if (photos > 0) say(std::string(tr({"Photos saved: ", "Fotos guardadas: ", "Fotos salvas: "})) + std::to_string(photos) + " (/switch/celosia_nx/Modo foto)");
        else if (photos == -1) say(tr({"No photo: not available with frame generation (LSFG).", "Sin foto: no disponible con la generación de fotogramas (LSFG).",
                                       "Sem foto: indisponível com a geração de quadros (LSFG)."}));
        else if (photos == -2) say(tr({"Could not write to the SD card.", "No se pudo escribir en la SD.", "Não foi possível gravar no cartão SD."}));
    }
    // v194: the game saved since hard mode was turned on: it may be turned off now (written at once).
    if (hardLocked && settings().memcardSaves.load(std::memory_order_relaxed) != hardSavesSeen) {
        hardLocked = false;
        save();
        std::fprintf(stderr, "[hard] game saved: hard mode may be turned off\n");
    }
    // v189: per-mode profiles: docking or undocking (the renderer's effective mode) applies that mode's profile.
    {
        static int lastDocked = -1;
        const int dockedNow = settings().docked.load(std::memory_order_relaxed) ? 1 : 0;
        if (dockedNow != lastDocked) {
            if (lastDocked >= 0 && profilesOn()) {
                apply();
                std::fprintf(stderr, "[profiles189] %s profile applied (preset %d)\n", dockedNow ? "docked" : "handheld", gv("preset"));
            }
            lastDocked = dockedNow;
        }
    }
    // Game-side switches, written on this (the game) thread and only when the menu changed them,
    // so the SOTC_NATIVE_* environment switches still hold until then.
    {
        static int lastShadows = -1, lastBody = -1;
        const int shadows = settings().shadows ? 1 : 0, body = settings().bodyShadows ? 1 : 0;
        if (lastShadows >= 0 && shadows != lastShadows) native_renderer::tuning().shadows = shadows != 0;
        if (lastBody >= 0 && body != lastBody) native_renderer::tuning().bodyShadows = body != 0;
        if (lastShadows < 0 && !shadows) native_renderer::tuning().shadows = false;
        if (lastBody < 0 && !body) native_renderer::tuning().bodyShadows = false;
        lastShadows = shadows;
        lastBody = body;
        native_renderer::tuning().heatHaze = settings().heatHaze.load(std::memory_order_relaxed); // v176 (the filter's switch)
        native_renderer::tuning().glow = settings().glow.load(std::memory_order_relaxed); // v177
        native_renderer::tuning().depthOfField = settings().depthOfField.load(std::memory_order_relaxed);
        native_renderer::tuning().reflections = settings().reflections.load(std::memory_order_relaxed); // v178
        native_renderer::tuning().refraction = settings().refraction.load(std::memory_order_relaxed);
        native_renderer::tuning().screenBlur = true; // v177: drawn; the camera's own blur follows "Motion blur"
    }
    if (!open) // v181: no on-screen counter (removed at the user's request)
        return;
    prepareFont();
    drawMenu();
    submit();
}
