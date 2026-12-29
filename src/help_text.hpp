#pragma once
// Help tab text in each language. No launcher types so the host tests can check it.
#include <array>
#include <span>
#include <string_view>

namespace help {

enum class Lang { English, Spanish, Portuguese, Chinese };

struct Topic {
  const char *title;
  const char *text;  // the launcher caps a description at 1024 bytes
};

// "es_MX", "pt-BR", "zh_CN", "zh-Hans", "es" -> by the first two letters (case-insensitive); anything else is English.
constexpr Lang langForLocale(std::string_view locale) {
  if (locale.size() >= 2) {
    const char a = locale[0] >= 'A' && locale[0] <= 'Z' ? static_cast<char>(locale[0] + 32) : locale[0];
    const char b = locale[1] >= 'A' && locale[1] <= 'Z' ? static_cast<char>(locale[1] + 32) : locale[1];
    if (a == 'e' && b == 's') return Lang::Spanish;
    if (a == 'p' && b == 't') return Lang::Portuguese;
    if (a == 'z' && b == 'h') return Lang::Chinese;
  }
  return Lang::English;
}

inline constexpr std::array<Topic, 7> kEnglish{{
    {"Getting started",
     "1. On the BE-Matica tab, tap Import structure and pick a .mcstructure (or a Java .litematic, which is "
     "converted).\n2. Choose it under Structure. The hologram appears with its corner where you stand.\n"
     "3. Build inside the blue ghost blocks. Blocks you place correctly disappear from the hologram."},
    {"Control panel",
     "The floating panel is on screen while BE-Matica Controls is on. Drag its header (the dots) to move it; "
     "the arrow folds it away.\nThe header shows how much of the shown structure is built.\n"
     "Move tab: the D-pad shifts the hologram one block the way you're facing (up = forward, left = your left), the ▲ / ▼ "
     "pair moves it up and down, Rotate +90° turns it, Mirror flips it, "
     "< and > pick a single layer, All shows every layer.\nBlocks tab: every block the structure needs; tap a "
     "row to tick it off."},
    {"Substitute a block",
     "Use another block where the type doesn't matter, e.g. cobblestone for 500 smooth stone.\n"
     "In the panel's Blocks tab, tap ⋯ on a row. Type part of a name and tap a result, or tap Held block and "
     "then tap any block while holding the replacement (that tap places nothing).\nEvery block of that type is "
     "replaced: hologram, Easy Place and counts follow. Substituted rows show *; tap ⋯ again for Undo. "
     "The structure file is not changed. Substitutions stay until you load another structure."},
    {"Lock and saved placement",
     "The structure, its position, rotation, mirror and layer view are saved whenever they change, and come "
     "back when you restart the game or rejoin.\nThe padlock in the panel header locks the placement: moving, "
     "rotating, mirroring and Move hologram to me are blocked until you unlock it."},
    {"Easy Place",
     "Turn it on in the Easy Place tab. Hold the block the structure wants, aim at its ghost block and tap: "
     "it is placed exactly there. Holding the wrong block tells you which one to hold.\nWater and lava: "
     "use a bucket and aim at the spot; the game pours it as usual."},
    {"Hologram look",
     "Hologram opacity, Block outlines and Tinted fill change how ghost blocks are drawn. Show hologram hides "
     "it without unloading the structure."},
    {"Where files go",
     "Imported structures are kept in Android/data/<launcher>/files/BE-Matica/structures. Tap Refresh list "
     "after adding files there yourself."},
}};

inline constexpr std::array<Topic, 7> kSpanish{{
    {"Primeros pasos",
     "1. En la pestaña BE-Matica, toca Import structure y elige un .mcstructure (o un .litematic de Java, que "
     "se convierte).\n2. Eligélo en Structure. El holograma aparece con su esquina donde estás parado.\n"
     "3. Construye dentro de los bloques fantasma azules. Los bloques que colocas bien desaparecen del holograma."},
    {"Panel de control",
     "El panel flotante se ve en pantalla mientras BE-Matica Controls esté activado. Arrastra su encabezado "
     "(los puntos) para moverlo; la flecha lo pliega.\nEl encabezado muestra cuánto de la estructura ya está "
     "construido.\nPestaña Move: la cruceta mueve el holograma un bloque hacia donde miras (arriba = adelante, "
     "izquierda = tu izquierda), el par ▲ / ▼ lo sube y lo baja, Rotate +90° lo gira, Mirror lo "
     "voltea, < y > eligen una sola capa, All muestra todas las capas.\nPestaña Blocks: todos los bloques que "
     "necesita la estructura; toca una fila para marcarla."},
    {"Sustituir un bloque",
     "Usa otro bloque cuando el tipo no importa, por ejemplo adoquín en lugar de 500 de piedra lisa.\n"
     "En la pestaña Blocks del panel, toca ⋯ en una fila. Escribe parte del nombre y toca un resultado, "
     "o toca Held block y luego toca cualquier bloque mientras sostienes el reemplazo (ese toque no coloca "
     "nada).\nSe reemplazan todos los bloques de ese tipo: el holograma, Easy Place y los conteos lo siguen. Las "
     "filas sustituidas muestran *; toca ⋯ otra vez para Undo. El archivo de la estructura no cambia. Las "
     "sustituciones duran hasta que cargues otra estructura."},
    {"Bloqueo y posición guardada",
     "La estructura, su posición, rotación, espejo y vista de capas se guardan cada vez que cambian, y "
     "regresan cuando reinicias el juego o vuelves a entrar.\nEl candado del encabezado del panel bloquea la "
     "posición: mover, rotar, voltear y Move hologram to me quedan bloqueados hasta que lo desbloquees."},
    {"Easy Place",
     "Actívalo en la pestaña Easy Place. Sostén el bloque que pide la estructura, apunta a su "
     "bloque fantasma y toca: se coloca justo ahí. Si sostienes el bloque equivocado, te dice cuál "
     "debes sostener.\nAgua y lava: usa una cubeta de agua o de lava y apunta al lugar; el juego la vacía "
     "como siempre."},
    {"Aspecto del holograma",
     "Hologram opacity, Block outlines y Tinted fill cambian cómo se dibujan los bloques fantasma. Show "
     "hologram lo oculta sin descargar la estructura."},
    {"Dónde van los archivos",
     "Las estructuras importadas se guardan en Android/data/<launcher>/files/BE-Matica/structures. Toca Refresh "
     "list después de agregar archivos ahí por tu cuenta."},
}};

inline constexpr std::array<Topic, 7> kPortuguese{{
    {"Primeiros passos",
     "1. Na aba BE-Matica, toque em Import structure e escolha um .mcstructure (ou um .litematic do Java, que "
     "é convertido).\n2. Escolha-o em Structure. O holograma aparece com o canto onde você está.\n"
     "3. Construa dentro dos blocos fantasma azuis. Os blocos que você coloca certo somem do holograma."},
    {"Painel de controle",
     "O painel flutuante fica na tela enquanto BE-Matica Controls estiver ligado. Arraste o cabeçalho (os "
     "pontos) para movê-lo; a seta o recolhe.\nO cabeçalho mostra quanto da estrutura já foi "
     "construído.\nAba Move: o direcional move o holograma um bloco para onde você olha (cima = frente, "
     "esquerda = sua esquerda), o par ▲ / ▼ sobe e desce, Rotate +90° gira, Mirror espelha, < e > "
     "escolhem uma única camada, All mostra todas.\nAba Blocks: todos os blocos que a estrutura precisa; "
     "toque em uma linha para marcá-la."},
    {"Trocar um bloco",
     "Use outro bloco quando o tipo não importa, por exemplo pedregulho no lugar de 500 de pedra lisa.\n"
     "Na aba Blocks do painel, toque em ⋯ em uma linha. Digite parte do nome e toque em um resultado, ou "
     "toque em Held block e depois em qualquer bloco segurando o substituto (esse toque não coloca "
     "nada).\nTodos os blocos desse tipo são trocados: holograma, Easy Place e contagens acompanham. As "
     "linhas trocadas mostram *; toque em ⋯ de novo para Undo. O arquivo da estrutura não muda. As "
     "trocas valem até você carregar outra estrutura."},
    {"Trava e posição salva",
     "A estrutura, a posição, a rotação, o espelho e a vista de camadas são salvos "
     "sempre que mudam, e voltam quando você reinicia o jogo ou entra de novo.\nO cadeado no cabeçalho "
     "do painel trava a posição: mover, girar, espelhar e Move hologram to me ficam bloqueados até "
     "você destravar."},
    {"Easy Place",
     "Ligue na aba Easy Place. Segure o bloco que a estrutura pede, mire no bloco fantasma e toque: ele é "
     "colocado exatamente ali. Se você segurar o bloco errado, o jogo avisa qual segurar.\nÁgua e "
     "lava: use um balde de água ou de lava e mire no lugar; o jogo despeja como de costume."},
    {"Visual do holograma",
     "Hologram opacity, Block outlines e Tinted fill mudam como os blocos fantasma são desenhados. Show "
     "hologram o esconde sem descarregar a estrutura."},
    {"Onde ficam os arquivos",
     "As estruturas importadas ficam em Android/data/<launcher>/files/BE-Matica/structures. Toque em Refresh "
     "list depois de adicionar arquivos lá por conta própria."},
}};

inline constexpr std::array<Topic, 7> kChinese{{
    {"快速上手",
     "1. 在 BE-Matica 标签页点击“导入结构”，选择 .mcstructure 文件（或 Java 版 .litematic，会自动转换）。\n"
     "2. 在“结构”中选择它，投影会以你脚下为起点角落出现。\n"
     "3. 在蓝色投影方块内建造，放置正确的方块会自动从投影中消失。"},
    {"控制面板",
     "开启 BE-Matica Controls 后屏幕会显示悬浮面板。拖动标题栏（圆点）可移动位置，箭头可折叠，标题栏显示建造进度。\n"
     "移动页：方向键沿视线移动一格（上=前，左=左），▲/▼ 上下移动，旋转 +90° 旋转，镜像翻转，< 和 > 选择单层，全部显示所有层。\n"
     "材料页：列出结构所需的全部方块，点击某一行可勾选标记完成。"},
    {"替换方块",
     "当方块种类不重要时可批量替换，例如用圆石替代 500 个平滑石头。\n"
     "在面板的材料页点击某行的 ⋯，输入名称搜索并点选，或点击“手持方块”后手持目标方块点击任意方块（不会放置）。\n"
     "投影、轻松放置和材料计数都会同步更新。已替换的行带 * 标记，再点 ⋯ 可撤销。原结构文件不会被修改。"},
    {"锁定与位置记忆",
     "加载的结构、位置、旋转、镜像和分层设置会在更改时自动保存，重启游戏或重进世界后自动恢复。\n"
     "面板标题栏的锁图标可锁定位置：解锁前无法移动、旋转、镜像或移动到当前位置。"},
    {"轻松放置",
     "在“轻松放置”标签页中开启。手持结构所需的方块，瞄准投影方块点击即可精准放置；手持错误方块时会提示正确方块。\n"
     "水和岩浆：使用水桶或岩浆桶瞄准目标位置正常倒出即可。"},
    {"投影外观",
     "投影不透明度、方块边框和半透明填充可调整投影方块的显示效果。关闭“显示投影”可暂时隐藏而不卸载结构。"},
    {"文件位置",
     "导入的结构保存在 Android/data/<启动器>/files/BE-Matica/structures。手动放入文件后请点击“刷新列表”。"},
}};

constexpr std::span<const Topic> topics(Lang lang) {
  return lang == Lang::Spanish      ? std::span<const Topic>(kSpanish)
         : lang == Lang::Portuguese ? std::span<const Topic>(kPortuguese)
         : lang == Lang::Chinese    ? std::span<const Topic>(kChinese)
                                    : std::span<const Topic>(kEnglish);
}

constexpr const char *languageLabel(Lang lang) {
  return lang == Lang::Spanish      ? "Idioma"
         : lang == Lang::Portuguese ? "Idioma"
         : lang == Lang::Chinese    ? "语言"
                                    : "Language";
}

}  // namespace help
