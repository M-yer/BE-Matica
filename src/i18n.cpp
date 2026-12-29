#include "i18n.hpp"

#include <atomic>
#include <cctype>
#include <cstring>

namespace bematica::i18n {
namespace {

std::atomic<int> gLang{static_cast<int>(Lang::English)};

std::string normLower(std::string_view v) {
  size_t a = 0, b = v.size();
  while (a < b && std::isspace(static_cast<unsigned char>(v[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(v[b - 1]))) --b;
  std::string out;
  out.reserve(b - a);
  for (size_t i = a; i < b; ++i) out += static_cast<char>(std::tolower(static_cast<unsigned char>(v[i])));
  return out;
}

// clang-format off
constexpr Entry kTable[] = {
    // Categories & navigation
    {"Easy Place", "Easy Place", "Easy Place", "轻松放置"},
    {"Placement & Layers", "Posición y capas", "Posição e camadas", "位置与分层"},
    {"Materials", "Materiales", "Materiais", "材料"},
    {"Capture", "Capturar", "Capturar", "导出选区"},
    {"Settings", "Ajustes", "Configurações", "设置"},
    {"Help", "Ayuda", "Ajuda", "帮助"},
    {"< Back", "< Volver", "< Voltar", "< 返回"},

    // Language setting
    {"Language", "Idioma", "Idioma", "语言"},
    {"Auto", "Automático", "Automático", "自动"},
    {"Menu, panel and help language (English fallback).",
     "Idioma del menú, panel y ayuda (inglés como respaldo).",
     "Idioma do menu, painel e ajuda (inglês como padrão).",
     "菜单、面板和帮助的显示语言（默认回退为英语）。"},

    // HUD layout settings
    {"HUD", "HUD", "HUD", "HUD 界面"},
    {"Lock HUD", "Bloquear HUD", "Travar HUD", "锁定 HUD"},
    {"Stops dragging the control panel and floating cube badge.",
     "Impide arrastrar el panel de control y el botón flotante.",
     "Impede arrastar o painel de controle e o botão flutuante.",
     "禁止拖动控制面板和悬浮方块按钮。"},
    {"Panel scale", "Escala del panel", "Escala do painel", "面板缩放"},
    {"Resize the floating control panel.",
     "Cambia el tamaño del panel de control flotante.",
     "Altera o tamanho do painel de controle flutuante.",
     "调整悬浮控制面板的大小。"},
    {"Badge scale", "Escala del botón", "Escala do botão", "悬浮按钮缩放"},
    {"Resize the floating cube badge.",
     "Cambia el tamaño del botón flotante.",
     "Altera o tamanho do botão flutuante.",
     "调整悬浮方块按钮的大小。"},
    {"Panel X", "Panel X", "Painel X", "面板 X 位置"},
    {"Horizontal position of the control panel (or drag its header).",
     "Posición horizontal del panel de control (o arrastra su encabezado).",
     "Posição horizontal do painel de controle (ou arraste o cabeçalho).",
     "控制面板的水平位置（也可直接拖动标题栏）。"},
    {"Panel Y", "Panel Y", "Painel Y", "面板 Y 位置"},
    {"Vertical position of the control panel (or drag its header).",
     "Posición vertical del panel de control (o arrastra su encabezado).",
     "Posição vertical do painel de controle (ou arraste o cabeçalho).",
     "控制面板的垂直位置（也可直接拖动标题栏）。"},
    {"Badge X", "Botón X", "Botão X", "按钮 X 位置"},
    {"Horizontal position of the floating cube badge (or drag it).",
     "Posición horizontal del botón flotante (o arrástralo).",
     "Posição horizontal do botão flutuante (ou arraste-o).",
     "悬浮方块按钮的水平位置（也可直接拖动）。"},
    {"Badge Y", "Botón Y", "Botão Y", "按钮 Y 位置"},
    {"Vertical position of the floating cube badge (or drag it).",
     "Posición vertical del botón flotante (o arrástralo).",
     "Posição vertical do botão flutuante (ou arraste-o).",
     "悬浮方块按钮的垂直位置（也可直接拖动）。"},
    {"Reset HUD layout", "Restablecer HUD", "Redefinir HUD", "重置 HUD 布局"},
    {"Restore the default panel and badge positions and sizes.",
     "Restaura las posiciones y tamaños predeterminados del panel y el botón.",
     "Restaura as posições e tamanhos padrão do painel e do botão.",
     "恢复面板和悬浮按钮的默认位置与缩放比例。"},
    {"HUD layout reset", "HUD restablecido", "HUD redefinido", "HUD 布局已重置"},
    {"HUD is locked", "El HUD está bloqueado", "O HUD está travado", "HUD 已锁定"},

    // Control panel (Move, Blocks, Substitute, Header)
    {"Here", "Aquí", "Aqui", "这里"},
    {"Rotate +90\xC2\xB0", "Girar +90\xC2\xB0", "Girar +90\xC2\xB0", "旋转 +90\xC2\xB0"},
    {"Mirror", "Espejo", "Espelhar", "镜像"},
    {"No layers", "Sin capas", "Sem camadas", "无分层"},
    {"Layer {0}/{1}", "Capa {0}/{1}", "Camada {0}/{1}", "层 {0}/{1}"},
    {"All {0} layers", "Las {0} capas", "Todas ({0})", "全部 {0} 层"},
    {"All", "Todo", "Tudo", "全部"},
    {"Hologram", "Holograma", "Holograma", "投影"},
    {"Progress", "Progreso", "Progresso", "进度"},
    {"Wrong block", "Bloque erróneo", "Bloco errado", "方块错误"},
    {"Wrong orientation", "Orientación", "Orientação", "朝向错误"},
    {"Extra", "Extra", "Extra", "多余"},
    {"{0}% built", "{0}% hecho", "{0}% pronto", "已建 {0}%"},
    {"No structure loaded", "Sin estructura", "Nenhuma estrutura", "未加载结构"},
    {"Hide done", "Ocultar listos", "Ocultar prontos", "隐藏已完成"},
    {"Shown layers", "Capas visibles", "Camadas visíveis", "当前显示层"},
    {"Whole build", "Toda la obra", "Obra inteira", "整个结构"},
    {"Missing {0}", "Faltan {0}", "Faltam {0}", "缺少 {0}"},
    {"Miss {0}", "Fal. {0}", "Fal. {0}", "缺 {0}"},
    {"Done", "Listo", "Pronto", "完成"},
    {"Have {0}", "Tienes {0}", "Tem {0}", "拥有 {0}"},
    {"Have ?", "Tienes ?", "Tem ?", "拥有 ?"},
    {"Everything is built", "Todo está construido", "Tudo construído", "已全部建成"},
    {"Replace {0} ({1})", "Reemplazar {0} ({1})", "Trocar {0} ({1})", "替换 {0} ({1})"},
    {"Search blocks...", "Buscar bloques...", "Buscar blocos...", "搜索方块..."},
    {"Type a block name", "Escribe un bloque", "Digite um bloco", "输入方块名称"},
    {"No block matches", "Sin resultados", "Nenhum resultado", "未找到匹配方块"},
    {"Held block", "En mano", "Na mão", "手持方块"},
    {"Undo", "Deshacer", "Desfazer", "撤销"},
    {"Back", "Volver", "Voltar", "返回"},

    // Look-at card
    {"Wants: {0}", "Quiere: {0}", "Pede: {0}", "需要: {0}"},
    {"Wants: {0} \xE2\x9C\x93", "Quiere: {0} \xE2\x9C\x93", "Pede: {0} \xE2\x9C\x93", "需要: {0} \xE2\x9C\x93"},

    // Main tab
    {"Open Ore UI menu", "Abrir menú Ore UI", "Abrir menu Ore UI", "打开 Ore UI 菜单"},
    {"This menu as a Minecraft screen (LeviDDUI).",
     "Este menú como una pantalla de Minecraft (LeviDDUI).",
     "Este menu como uma tela do Minecraft (LeviDDUI).",
     "以 Minecraft 原生界面打开此菜单（需要 LeviDDUI）。"},
    {"Import structure", "Importar estructura", "Importar estrutura", "导入结构"},
    {"Pick a .mcstructure file, or a Java .litematic to convert, from your phone.",
     "Elige un archivo .mcstructure o un .litematic de Java para convertir desde tu teléfono.",
     "Escolha um arquivo .mcstructure ou um .litematic do Java para converter do seu celular.",
     "从手机中选择 .mcstructure 文件或 Java 版 .litematic 文件进行转换。"},
    {"Structure", "Estructura", "Estrutura", "结构"},
    {"Import a structure to get started.",
     "Importa una estructura para empezar.",
     "Importe uma estrutura para começar.",
     "导入一个结构即可开始。"},
    {"Schematics folder", "Carpeta de estructuras", "Pasta de estruturas", "结构文件夹"},
    {"Also list every .mcstructure and .litematic in this folder and its subfolders. Folders outside the launcher's own need All files access for LeviLauncher.",
     "También lista los .mcstructure y .litematic de esta carpeta y sus subcarpetas. Carpetas fuera del lanzador requieren acceso a todos los archivos.",
     "Também lista todos os .mcstructure e .litematic desta pasta e subpastas. Pastas fora do launcher exigem acesso a todos os arquivos.",
     "同时扫描该文件夹及其子文件夹中的所有 .mcstructure 和 .litematic 文件。访问启动器目录以外的位置需要授予所有文件访问权限。"},
    {"Use Download folder", "Usar carpeta Descargas", "Usar pasta Downloads", "使用下载文件夹"},
    {"Pull all schematics from /sdcard/Download.",
     "Cargar todas las estructuras desde /sdcard/Download.",
     "Carregar todas as estruturas de /sdcard/Download.",
     "扫描 /sdcard/Download 中的所有结构文件。"},
    {"Panel style", "Estilo del panel", "Estilo do painel", "面板样式"},
    {"Ore UI: the dark look of the game's new menus. Minecraft: the classic grey boxes. Flat: plain dark.",
     "Ore UI: el aspecto oscuro de los nuevos menús. Minecraft: cajas grises clásicas. Plano: oscuro simple.",
     "Ore UI: visual escuro dos novos menus. Minecraft: caixas cinzas clássicas. Plano: escuro simples.",
     "Ore UI：新版深色界面；Minecraft：经典灰色方框；Flat：简洁深色。"},
    {"Ore UI", "Ore UI", "Ore UI", "Ore UI"},
    {"Minecraft", "Minecraft", "Minecraft", "Minecraft"},
    {"Flat", "Plano", "Plano", "简洁"},
    {"Show hologram", "Mostrar holograma", "Mostrar holograma", "显示投影"},
    {"Real block textures (experimental)", "Texturas reales (experimental)", "Texturas reais (experimental)", "真实方块材质（实验性）"},
    {"Draw the ghost blocks (up to 96 blocks away) with the game's own models and textures. Turn off if anything looks wrong.",
     "Dibuja los bloques fantasma (hasta 96 bloques) con los modelos y texturas del juego. Desactívalo si algo se ve mal.",
     "Desenha os blocos fantasma (até 96 blocos) com os modelos e texturas do jogo. Desative se algo parecer errado.",
     "使用游戏自带的模型和材质渲染投影方块（最远 96 格）。如显示异常请关闭。"},
    {"Move hologram to me", "Mover holograma aquí", "Mover holograma para mim", "移动投影到当前位置"},
    {"Puts the structure's corner where you stand.",
     "Coloca la esquina de la estructura donde estás parado.",
     "Coloca o canto da estrutura onde você está.",
     "将结构的起点角落移动到你脚下。"},
    {"Hologram opacity", "Opacidad del holograma", "Opacidade do holograma", "投影不透明度"},
    {"Block outlines", "Bordes de bloques", "Contornos de blocos", "方块边框"},
    {"Light blue edges on every ghost block.",
     "Bordes celestes en cada bloque fantasma.",
     "Bordas azul-claras em cada bloco fantasma.",
     "为每个投影方块显示浅蓝色边框。"},
    {"Tinted fill", "Relleno translúcido", "Preenchimento translúcido", "半透明填充"},
    {"Coloured see-through faces. Turn off for outlines only.",
     "Caras translúcidas de color. Desactívalo para ver solo bordes.",
     "Faces translúcidas coloridas. Desative para ver apenas contornos.",
     "显示彩色半透明方块表面。关闭后仅显示边框。"},
    {"Build verifier", "Verificador de obra", "Verificador de obra", "建造校验器"},
    {"Marks built blocks that differ from the structure: red = wrong block, yellow = wrong orientation, magenta = a block where the structure wants air. Only shown layers are checked.",
     "Marca bloques distintos a la estructura: rojo = bloque erróneo, amarillo = orientación, magenta = sobra un bloque. Solo revisa las capas visibles.",
     "Marca blocos diferentes da estrutura: vermelho = bloco errado, amarelo = orientação, magenta = bloco sobrando. Verifica apenas as camadas visíveis.",
     "标记与结构不符的已建方块：红色=方块错误，黄色=朝向错误，品红=多余方块。仅检查当前显示的层。"},
    {"Verifier: Wrong block", "Verificador: Bloque erróneo", "Verificador: Bloco errado", "校验：方块错误"},
    {"Verifier: Wrong orientation", "Verificador: Orientación", "Verificador: Orientação", "校验：朝向错误"},
    {"Verifier: Extra block", "Verificador: Bloque extra", "Verificador: Bloco extra", "校验：多余方块"},
    {"Verifier: Progress line", "Verificador: Línea de progreso", "Verificador: Linha de progresso", "校验：进度行"},
    {"Marker and count line in the panel.",
     "Marcador y línea de conteo en el panel.",
     "Marcador e linha de contagem no painel.",
     "在世界和面板中显示标记与计数。"},
    {"Marker fill opacity", "Opacidad de relleno", "Opacidade do preenchimento", "标记填充不透明度"},
    {"Marker outline opacity", "Opacidad del borde", "Opacidade do contorno", "标记边框不透明度"},
    {"Refresh list", "Actualizar lista", "Atualizar lista", "刷新列表"},

    // Map art section
    {"Map art", "Mapa de arte", "Arte de mapa", "地图画"},
    {"Choose picture", "Elegir imagen", "Escolher imagem", "选择图片"},
    {"Pick a PNG or JPEG.", "Elige un PNG o JPEG.", "Escolha um PNG ou JPEG.", "选择一张 PNG 或 JPEG 图片。"},
    {"Maps wide", "Mapas de ancho", "Mapas de largura", "宽度（地图数）"},
    {"Maps long", "Mapas de largo", "Mapas de comprimento", "长度（地图数）"},
    {"Build mode", "Modo de construcción", "Modo de construção", "建造模式"},
    {"Staircase", "Escalera", "Escada", "阶梯"},
    {"Resampling", "Remuestreo", "Reamostragem", "缩放采样"},
    {"Area average", "Promedio de área", "Média de área", "区域平均"},
    {"Nearest (pixel art)", "Más cercano (pixel art)", "Mais próximo (pixel art)", "最近邻（像素画）"},
    {"Dithering", "Tramado", "Pontilhamento", "抖动算法"},
    {"None", "Ninguno", "Nenhum", "无"},
    {"Edit color palette", "Editar paleta de colores", "Editar paleta de cores", "编辑调色板"},
    {"Disabled", "Desactivado", "Desativado", "禁用"},
    {"Create", "Crear", "Criar", "生成"},

    // Easy Place tab
    {"Tap where a ghost block is to place it there. Only the right block is placed: hold it in your hand.",
     "Toca donde haya un bloque fantasma para colocarlo ahí. Solo coloca el bloque correcto que sostienes.",
     "Toque onde houver um bloco fantasma para colocá-lo ali. Só coloca o bloco certo que está na sua mão.",
     "点击投影方块即可精准放置。手持正确方块时才会放置。"},
    {"Air build", "Construir en el aire", "Construir no ar", "凌空放置"},
    {"Place ghost blocks in mid-air, even with nothing next to them.",
     "Coloca bloques fantasma en el aire, aunque no haya nada junto a ellos.",
     "Coloca blocos fantasma no ar, mesmo sem nada ao lado.",
     "允许在半空中放置投影方块，无需相邻支撑方块。"},
    {"Auto-select block", "Autoseleccionar bloque", "Selecionar bloco automaticamente", "自动选方块"},
    {"Select or pick the block a ghost block needs into an empty hotbar slot.",
     "Selecciona o toma el bloque que pide el holograma en la barra rápida.",
     "Seleciona ou pega o bloco que o holograma precisa na barra rápida.",
     "自动切换或拾取投影所需的方块到快捷栏。"},
    {"Printer", "Impresora", "Impressora", "打印机"},
    {"Hold the place button: the nearest ghost blocks in reach get filled with blocks from your hand or hotbar, wherever you aim. Singleplayer and your own worlds only.",
     "Mantén el botón de colocar para rellenar los bloques fantasma cercanos desde tu barra rápida. Solo en tus propios mundos.",
     "Segure o botão de colocar para preencher os blocos fantasma próximos com sua barra rápida. Apenas em seus próprios mundos.",
     "按住放置键即可自动填充范围内最近的投影方块。默认仅限单人或自建世界。"},
    {"Printer on servers", "Impresora en servidores", "Impressora em servidores", "在服务器启用打印机"},
    {"Also run the Printer on servers. Only on servers without anti-cheat, where printing is allowed: anti-cheat servers can kick or ban you for it.",
     "Usa la Impresora en servidores sin anticheat donde esté permitido; otros servidores pueden expulsarte.",
     "Usa a Impressora em servidores sem anticheat onde for permitido; outros servidores podem banir você.",
     "允许在服务器上使用打印机。仅限允许且无反作弊的服务器，否则可能被踢出或封禁。"},
    {"Paste structure", "Pegar estructura", "Colar estrutura", "粘贴结构"},
    {"Creative, singleplayer or your own world: sets every block of the hologram in the world at once. Cannot be undone.",
     "Creativo y mundo propio: coloca todos los bloques del holograma de una vez. No se puede deshacer.",
     "Criativo e mundo próprio: coloca todos os blocos do holograma de uma vez. Não pode ser desfeito.",
     "仅限创造模式和自建世界：一次性放置全部投影方块，无法撤销。"},
    {"How it works", "Cómo funciona", "Como funciona", "使用说明"},
    {"Aim at a ghost block, or through it at the ground behind, and tap to place. Taps outside the hologram place blocks normally.\nHolding the wrong block shows which one to hold instead.\nWith Placement & Layers set to One layer, the next layer starts by itself when one is finished.",
     "Apunta a un bloque fantasma y toca para colocarlo. Los toques fuera del holograma funcionan normal.\nSi sostienes el bloque incorrecto, te muestra cuál usar.\nEn Una capa, al terminarla avanza sola a la siguiente.",
     "Mire em um bloco fantasma e toque para colocá-lo. Toques fora do holograma funcionam normalmente.\nSe segurar o bloco errado, mostra qual usar.\nEm Uma camada, ao terminar ela avança sozinha para a próxima.",
     "瞄准投影方块（或透过它瞄准后方地面）并点击即可放置；投影外正常放置。\n手持错误方块时会提示所需方块。\n单层模式下，完成当前层后会自动切换下一层。"},

    // Placement & Layers tab
    {"D-pad (follows your view)", "Cruceta (sigue tu vista)", "Direcional (segue sua visão)", "方向键（跟随视角）"},
    {"Height (Y)", "Altura (Y)", "Altura (Y)", "高度 (Y)"},
    {"Turn", "Giro", "Girar", "旋转与镜像"},
    {"Layers", "Capas", "Camadas", "分层"},
    {"\xE2\x96\xB2  Forward", "\xE2\x96\xB2  Adelante", "\xE2\x96\xB2  Frente", "\xE2\x96\xB2  向前"},
    {"\xE2\x97\x80  Left", "\xE2\x97\x80  Izquierda", "\xE2\x97\x80  Esquerda", "\xE2\x97\x80  向左"},
    {"\xE2\x96\xB6  Right", "\xE2\x96\xB6  Derecha", "\xE2\x96\xB6  Direita", "\xE2\x96\xB6  向右"},
    {"\xE2\x96\xBC  Back", "\xE2\x96\xBC  Atrás", "\xE2\x96\xBC  Trás", "\xE2\x96\xBC  向后"},
    {"\xE2\x96\xB2  Raise  (+Y)", "\xE2\x96\xB2  Subir  (+Y)", "\xE2\x96\xB2  Subir  (+Y)", "\xE2\x96\xB2  上升  (+Y)"},
    {"\xE2\x96\xBC  Lower  (-Y)", "\xE2\x96\xBC  Bajar  (-Y)", "\xE2\x96\xBC  Descer  (-Y)", "\xE2\x96\xBC  下降  (-Y)"},
    {"Show", "Mostrar", "Mostrar", "显示模式"},
    {"One layer", "Una capa", "Uma camada", "单层"},
    {"Up to layer", "Hasta la capa", "Até a camada", "至此层"},
    {"Layer", "Capa", "Camada", "层数"},
    {"Layer up", "Subir capa", "Camada acima", "上一层"},
    {"Layer down", "Bajar capa", "Camada abaixo", "下一层"},

    // Capture tab
    {"Save part of the world as a structure",
     "Guardar parte del mundo como estructura",
     "Salvar parte do mundo como estrutura",
     "将世界中的选区保存为结构"},
    {"Set two corners, then Capture. Aim at a block and use Looked-at block, or stand there and use My position. Show hologram must be on to see the box and to use the looked-at block. Chests' contents, entities and waterlogging are not saved.",
     "Fija dos esquinas y toca Capturar. Usa Bloque mirado o Mi posición. Mostrar holograma debe estar activo para ver la caja. No se guardan cofres, entidades ni agua embebida.",
     "Defina dois cantos e toque em Capturar. Use Bloco mirado ou Minha posição. Mostrar holograma precisa estar ligado para ver a caixa. Conteúdo de baús, entidades e alagamento não são salvos.",
     "设置两个对角点后点击导出。可使用脚下位置或准星指向方块。需开启显示投影才能看到选区框。不保存箱子内容、实体和含水状态。"},
    {"Point 1", "Punto 1", "Ponto 1", "选区点 1"},
    {"Point 2", "Punto 2", "Ponto 2", "选区点 2"},
    {"Use my position", "Usar mi posición", "Usar minha posição", "使用当前位置"},
    {"Use looked-at block", "Usar bloque mirado", "Usar bloco mirado", "使用准星方块"},
    {"File name", "Nombre de archivo", "Nome do arquivo", "文件名"},
    {"Saved in the structures folder as <name>.mcstructure; an existing file is never overwritten.",
     "Se guarda en la carpeta structures como <nombre>.mcstructure; nunca sobrescribe archivos existentes.",
     "Salvo na pasta structures como <nome>.mcstructure; arquivos existentes nunca são sobrescritos.",
     "以 <名称>.mcstructure 保存到结构文件夹；绝不覆盖已有文件。"},
    {"Clear selection", "Limpiar selección", "Limpar seleção", "清除选区"},
    {"Save", "Guardar", "Salvar", "保存"},
    {"Set point 1 and point 2 to select a box.",
     "Fija el punto 1 y el punto 2 para seleccionar una caja.",
     "Defina o ponto 1 e o ponto 2 para selecionar uma caixa.",
     "请先设置点 1 和点 2 以选择区域。"},

    // Settings tab
    {"Placement", "Posición", "Posição", "放置设置"},
    {"Lock placement", "Bloquear posición", "Travar posição", "锁定位置"},
    {"Stops moving, rotating and mirroring the structure. Also the padlock on the panel.",
     "Impide mover, girar y espejar la estructura. También es el candado del panel.",
     "Impede mover, girar e espelhar a estrutura. Também é o cadeado do painel.",
     "禁止移动、旋转和镜像结构，与面板上的锁图标同步。"},
    {"Auto-lock", "Bloqueo automático", "Trava automática", "自动锁定"},
    {"Lock the placement by itself once this much of the structure is built.",
     "Bloquea la posición automáticamente al alcanzar este porcentaje construido.",
     "Trava a posição automaticamente ao atingir esta porcentagem construída.",
     "当建造进度达到设定比例时自动锁定位置。"},
    {"Auto-lock at", "Bloquear al", "Travar em", "自动锁定阈值"},
    {"Remember placement", "Recordar posición", "Lembrar posição", "记住放置位置"},
    {"Bring the structure back where it was when the game restarts or you rejoin.",
     "Restaura la estructura donde estaba al reiniciar el juego o volver a entrar.",
     "Restaura a estrutura onde estava ao reiniciar o jogo ou entrar novamente.",
     "重启游戏或重新进入世界时恢复上次的结构与位置。"},
    {"Look-at info", "Info al mirar", "Info ao mirar", "准星方块提示"},
    {"Name the block under the crosshair, and what the structure wants in its place.",
     "Muestra el bloque bajo la mira y el que pide la estructura en ese lugar.",
     "Mostra o bloco sob a mira e o que a estrutura pede nesse lugar.",
     "显示准星指向的方块以及结构在该位置需要的方块。"},
    {"Diagnostics", "Diagnóstico", "Diagnóstico", "诊断"},
    {"Save log to Downloads", "Guardar registro en Descargas", "Salvar log em Downloads", "保存日志到下载目录"},
    {"Save recent sessions for a bug report (up to 512 KB).",
     "Guarda sesiones recientes para reportar errores (hasta 512 KB).",
     "Salva sessões recentes para relatório de bugs (até 512 KB).",
     "保存最近会话日志用于反馈问题（最多 512 KB）。"},
    {"Location", "Ubicación", "Localização", "坐标位置"},
    {"World position of the structure's corner. Type a number to move it there.",
     "Posición en el mundo de la esquina de la estructura. Escribe un número para moverla.",
     "Posição no mundo do canto da estrutura. Digite um número para movê-la.",
     "结构起点角落的世界坐标，输入数字即可移动。"},

    // Common toasts / feedback
    {"Placement locked", "Posición bloqueada", "Posição travada", "位置已锁定"},
    {"Placement unlocked", "Posición desbloqueada", "Posição destravada", "位置已解锁"},
    {"Placement is locked", "La posición está bloqueada", "A posição está travada", "位置已锁定"},
    {"Hologram moved to you", "Holograma movido hacia ti", "Holograma movido para você", "已将投影移动到你这里"},
    {"Load a structure first", "Carga una estructura primero", "Carregue uma estrutura primeiro", "请先加载一个结构"},
    {"Paste works in singleplayer or your own world only",
     "Pegar solo funciona en un jugador o en tu propio mundo",
     "Colar funciona apenas em um jogador ou no seu próprio mundo",
     "粘贴仅限单人模式或你自己的世界"},
    {"Structure complete!", "¡Estructura completa!", "Estrutura concluída!", "结构已全部建成！"},
    {"Layer {0} done, now layer {1}",
     "Capa {0} lista, ahora capa {1}",
     "Camada {0} concluída, agora camada {1}",
     "第 {0} 层已完成，切换至第 {1} 层"},
    {"Placement locked at {0}% built",
     "Posición bloqueada al {0}%",
     "Posição travada em {0}%",
     "建造达到 {0}%，位置已自动锁定"},
    {"Capture saved", "Captura guardada", "Captura salva", "选区已保存"},
    {"Capture failed", "Error al capturar", "Falha ao capturar", "导出失败"},
    {"The Ore UI menu needs the LeviDDUI mod and an open world",
     "El menú Ore UI requiere el mod LeviDDUI y un mundo abierto",
     "O menu Ore UI precisa do mod LeviDDUI e de um mundo aberto",
     "Ore UI 菜单需要安装 LeviDDUI 模组并进入世界"},
};
// clang-format on

const char *pick(const Entry &e, Lang lang) {
  const char *s = nullptr;
  switch (lang) {
    case Lang::English: s = e.en; break;
    case Lang::Spanish: s = e.es; break;
    case Lang::Portuguese: s = e.pt; break;
    case Lang::Chinese: s = e.zh; break;
  }
  return (s && s[0]) ? s : e.en;
}

}  // namespace

std::string normalizeSetting(std::string_view value) {
  const std::string n = normLower(value);
  if (n == "auto" || n == "system" || n == "default") return "auto";
  if (n == "en" || n.starts_with("en_") || n.starts_with("en-") || n == "english") return "en";
  if (n == "es" || n.starts_with("es_") || n.starts_with("es-") || n == "spanish" || n == "espa\xC3\xB1ol")
    return "es";
  if (n == "pt" || n.starts_with("pt_") || n.starts_with("pt-") || n == "portuguese" || n == "portugu\xC3\xAAs")
    return "pt";
  if (n == "zh" || n.starts_with("zh_") || n.starts_with("zh-") || n == "chinese" || n == "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87")
    return "zh";
  return "auto";
}

Lang langForLocale(std::string_view locale) {
  const std::string n = normLower(locale);
  if (n.starts_with("es")) return Lang::Spanish;
  if (n.starts_with("pt")) return Lang::Portuguese;
  if (n.starts_with("zh")) return Lang::Chinese;
  return Lang::English;
}

Lang resolve(std::string_view setting, std::string_view deviceLocale) {
  const std::string n = normLower(setting);
  if (n == "en" || n.starts_with("en_") || n.starts_with("en-")) return Lang::English;
  if (n == "es" || n.starts_with("es_") || n.starts_with("es-")) return Lang::Spanish;
  if (n == "pt" || n.starts_with("pt_") || n.starts_with("pt-")) return Lang::Portuguese;
  if (n == "zh" || n.starts_with("zh_") || n.starts_with("zh-")) return Lang::Chinese;
  if (n == "auto" || n.empty()) return langForLocale(deviceLocale);
  return Lang::English;
}

void setLang(Lang lang) { gLang.store(static_cast<int>(lang), std::memory_order_relaxed); }

Lang currentLang() {
  const int v = gLang.load(std::memory_order_relaxed);
  return v >= 0 && v <= static_cast<int>(Lang::Chinese) ? static_cast<Lang>(v) : Lang::English;
}

const char *tr(const char *key, Lang lang) {
  if (!key || !key[0]) return "";
  if (lang == Lang::English) return key;
  for (const Entry &e : kTable) {
    if (std::strcmp(e.en, key) == 0) return pick(e, lang);
  }
  return key;
}

const char *tr(const char *key) { return tr(key, currentLang()); }

std::string fmt(const char *key, std::string_view a0, std::string_view a1, Lang lang) {
  std::string out(tr(key, lang));
  for (size_t pos = 0; (pos = out.find("{0}", pos)) != std::string::npos;) {
    out.replace(pos, 3, a0);
    pos += a0.size();
  }
  for (size_t pos = 0; (pos = out.find("{1}", pos)) != std::string::npos;) {
    out.replace(pos, 3, a1);
    pos += a1.size();
  }
  return out;
}

std::span<const Entry> entries() { return kTable; }

}  // namespace bematica::i18n
