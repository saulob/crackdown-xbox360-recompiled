#include "launcher_l10n.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "online_pt_br_text.h"

namespace crackdown {
namespace {

std::atomic<bool> g_pt_br{false};
std::mutex g_language_mutex;
std::string g_language_key = "en-US";

const std::unordered_map<std::string_view, const char*>& PtBrTable() {
  static const std::unordered_map<std::string_view, const char*> kTable = {
      // Footer & global TRG UI
      {"Play", "Jogar"},
      {"PLAY", "JOGAR"},
      {"Save", "Salvar"},
      {"Quit", "Sair"},
      {"Sponsor on GitHub", "Apoiar no GitHub"},
      {"Play applies the changes. Save keeps them without starting.",
       "Jogar aplica as altera\xC3\xA7\xC3\xB5""es. Salvar guarda sem iniciar."},
      {"Enter  Play     Alt+F4  Quit     Ctrl+S  Save",
       "Enter  Jogar     Alt+F4  Sair     Ctrl+S  Salvar"},
      {"Enter  Play     Esc  Quit     Ctrl+S  Save",
       "Enter  Jogar     Esc  Sair     Ctrl+S  Salvar"},
      {"Settings saved.", "Configura\xC3\xA7\xC3\xB5""es salvas."},
      {"Could not save the settings.", "N\xC3\xA3o foi poss\xC3\xADvel salvar as configura\xC3\xA7\xC3\xB5""es."},
      {"Settings saved. Starting game...", "Configura\xC3\xA7\xC3\xB5""es salvas. Iniciando o jogo..."},
      {"Wait for the install to finish.", "Aguarde a instala\xC3\xA7\xC3\xA3o terminar."},
      {"Wait for the current install to finish.", "Aguarde a instala\xC3\xA7\xC3\xA3o atual terminar."},
      {"The game files are not ready: see the Play page.",
       "Os arquivos do jogo n\xC3\xA3o est\xC3\xA3o prontos: veja a p\xC3\xA1gina Jogar."},
      {"Could not start the game in a new window. Press Play to try again.",
       "N\xC3\xA3o foi poss\xC3\xADvel iniciar o jogo em uma nova janela. Pressione Jogar para tentar novamente."},
      {"Cancel", "Cancelar"},
      {"Off", "Desligado"},
      {"On", "Ligado"},
      {"Hidden", "Oculto"},
      {"Shown", "Vis\xC3\xADvel"},
      {"Default", "Padr\xC3\xA3o"},
      {"Reset", "Redefinir"},
      {"Reset all settings", "Redefinir todas as configura\xC3\xA7\xC3\xB5""es"},
      {"Reset to defaults", "Restaurar padr\xC3\xB5""es"},
      {"Reset all", "Redefinir tudo"},
      {"All settings reset to defaults.", "Todas as configura\xC3\xA7\xC3\xB5""es foram redefinidas para os padr\xC3\xB5""es."},
      {"Reset all settings to their defaults?", "Redefinir todas as configura\xC3\xA7\xC3\xB5""es para os padr\xC3\xB5""es?"},
      {"Put every setting on every page back to its default.",
       "Volta todas as configura\xC3\xA7\xC3\xB5""es de todas as p\xC3\xA1ginas ao padr\xC3\xA3o."},
      {"Show launcher on startup", "Mostrar launcher ao iniciar"},
      {"When off, the game starts directly. Hold Shift while starting to open the launcher anyway.",
       "Desligado, o jogo inicia direto. Segure Shift ao abrir para mostrar o launcher mesmo assim."},

      // Sidebar pages & subtitles
      {"Check the game files and start playing.", "Verifique os arquivos do jogo e comece a jogar."},
      {"DLC", "DLC"},
      {"Optional downloadable content and Title Update 6.",
       "Conte\xC3\xBA""do adicional opcional e Title Update 6."},
      {"Additional weapons, Agency vehicles and gameplay activities.",
       "Armas adicionais, ve\xC3\xAD""culos da Ag\xC3\xAAncia e atividades de jogo."},
      {"Active", "Ativo"},
      {"Requires Title Update 6 and Free-For-All Pack", "Requer Title Update 6 e Free-For-All Pack"},
      {"Requires Free-For-All Pack", "Requer o Free-For-All Pack"},
      {"Free-For-All Pack could not be verified. Reinstall it from your original package.",
       "N\xC3\xA3o foi poss\xC3\xAD""vel verificar o Free-For-All Pack. Reinstale-o a partir do seu pacote original."},
      {"Display", "Tela"},
      {"Window, monitor and how the picture fits your screen.",
       "Janela, monitor e como a imagem se ajusta \xC3\xA0 tela."},
      {"Graphics", "Gr\xC3\xA1""ficos"},
      {"Graphics card, render resolution, anti-aliasing and texture filtering.",
       "Placa de v\xC3\xAD""deo, resolu\xC3\xA7\xC3\xA3o de renderiza\xC3\xA7\xC3\xA3o, anti-aliasing e filtragem de textura."},
      {"Gameplay", "Jogabilidade"},
      {"Language, frame rate, and what the window shows while you play.",
       "Idioma, taxa de quadros e o que a janela mostra enquanto voc\xC3\xAA joga."},
      {"Cheats", "Trapa\xC3\xA7""as"},
      {"Optional gameplay modifiers", "Modificadores opcionais de jogabilidade"},
      {"Controls", "Controles"},
      {"Controller, keyboard and mouse.", "Controle, teclado e mouse."},
      {"Achievements", "Conquistas"},
      {"Your achievements on this PC.", "Suas conquistas neste PC."},
      {"Bug Report", "Reportar Bug"},
      {"Collect diagnostics and report a problem.", "Colete diagn\xC3\xB3""sticos e relate um problema."},
      {"About", "Sobre"},
      {"About this port, and where your files and settings live.",
       "Sobre este port e onde ficam seus arquivos e configura\xC3\xA7\xC3\xB5""es."},

      // Play page
      {"Ready to play", "Pronto para jogar"},
      {"Installing game files", "Instalando arquivos do jogo"},
      {"Different version of the game", "Vers\xC3\xA3o diferente do jogo"},
      {"Game files incomplete", "Arquivos do jogo incompletos"},
      {"Game files needed", "Arquivos do jogo necess\xC3\xA1rios"},
      {"This port requires your own copy of the Crackdown disc.",
       "Este port requer sua pr\xC3\xB3pria c\xC3\xB3pia do disco de Crackdown."},
      {"Game files", "Arquivos do jogo"},
      {"Reinstall from disc image...", "Reinstalar de imagem de disco..."},
      {"Install from disc image...", "Instalar de imagem de disco..."},
      {"Install from folder...", "Instalar de uma pasta..."},
      {"Game version", "Vers\xC3\xA3o do jogo"},
      {"Original release", "Vers\xC3\xA3o original"},

      // Display page
      {"Display mode", "Modo de exibi\xC3\xA7\xC3\xA3o"},
      {"How the game starts. Borderless Fullscreen fills the monitor. F11 switches while playing.",
       "Como o jogo inicia. Tela cheia sem bordas preenche o monitor. F11 alterna durante o jogo."},
      {"Windowed", "Janela"},
      {"Borderless Fullscreen", "Tela cheia sem bordas"},
      {"Window size", "Tamanho da janela"},
      {"The game's picture area in Windowed mode, in screen pixels. Only sizes that fit the monitor are listed.",
       "A \xC3\xA1rea da imagem do jogo no modo Janela, em pixels da tela. S\xC3\xB3 aparecem os tamanhos que cabem "
       "no monitor."},
      {"(shrunk to fit the monitor)", "(reduzido para caber no monitor)"},
      {"Fit to monitor", "Ajustar ao monitor"},
      {"(custom)", "(personalizado)"},
      {"Monitor", "Monitor"},
      {"The display the game opens on.", "A tela em que o jogo abre."},
      {"Aspect Ratio", "Propor\xC3\xA7\xC3\xA3o"},
      {"The shape the game renders. Wider shapes show more of the scene to the sides. Auto follows the monitor in "
       "Borderless Fullscreen and the window in Windowed mode.",
       "O formato em que o jogo renderiza. Formatos mais largos mostram mais da cena nas laterais. Autom\xC3\xA1tico "
       "segue o monitor em Tela cheia sem bordas e a janela no modo Janela."},
      {"Auto (match display)", "Autom\xC3\xA1tico (igual ao monitor)"},
      {"VSync", "VSync"},
      {"On prevents tearing. Off allows it, for the lowest latency and G-Sync/FreeSync.",
       "Ligado evita tearing. Desligado permite, para menor lat\xC3\xAAncia e G-Sync/FreeSync."},
      {"Presentation", "Apresenta\xC3\xA7\xC3\xA3o"},
      {"Letterbox", "Letterbox"},
      {"Stretch", "Esticar"},

      // Graphics page
      {"Graphics card", "Placa de v\xC3\xAD""deo"},
      {"Selects which GPU renders the game and restarts the game window.",
       "Seleciona qual GPU renderiza o jogo e reinicia a janela do jogo."},
      {"Render resolution", "Resolu\xC3\xA7\xC3\xA3o de renderiza\xC3\xA7\xC3\xA3o"},
      {"Draws the game at a multiple of its own picture, then scales it to the window. Higher is sharper and "
       "costs more GPU time. Window size is separate.",
       "Renderiza o jogo em um m\xC3\xBAltiplo de sua imagem interna e ajusta \xC3\xA0 janela. Valores maiores s\xC3\xA3o mais "
       "n\xC3\xADtidos e usam mais GPU. O tamanho da janela \xC3\xA9 independente."},
      {"Internal render resolution", "Resolu\xC3\xA7\xC3\xA3o interna de renderiza\xC3\xA7\xC3\xA3o"},
      {"Renders the game internally at a lower resolution, then scales it to the selected render resolution. "
       "Lower values improve GPU performance but reduce image sharpness.",
       "Renderiza internamente em resolu\xC3\xA7\xC3\xA3o menor e escala para a resolu\xC3\xA7\xC3\xA3o escolhida. Valores menores "
       "melhoram o desempenho da GPU, mas reduzem a nitidez."},
      {"100% Native", "100% Nativo"},
      {"75% Performance", "75% Desempenho"},
      {"50% Low-end", "50% Baixo consumo"},
      {"Field of View", "Campo de vis\xC3\xA3o"},
      {"How much of the scene the game camera shows. 70\xC2\xB0 is the original view, measured across a 4:3 picture; "
       "wider aspect ratios add to the sides on top of it. Aiming, sniper and vehicle views keep their zoom, and "
       "cinematics keep the original framing. Higher values draw more of the city and can lower the frame rate.",
       "Quanto da cena a c\xC3\xA2mera do jogo mostra. 70\xC2\xB0 \xC3\xA9 a vis\xC3\xA3o original, medida em uma imagem 4:3; "
       "propor\xC3\xA7\xC3\xB5""es mais largas acrescentam \xC3\xA0s laterais al\xC3\xA9m disso. Mira, sniper e ve\xC3\xAD""culos "
       "mant\xC3\xAAm o zoom, e as cinem\xC3\xA1ticas mant\xC3\xAAm o enquadramento original. Valores maiores desenham mais "
       "da cidade e podem reduzir a taxa de quadros."},
      {"Original (70\xC2\xB0)", "Original (70\xC2\xB0)"},
      {"Anti-aliasing", "Anti-aliasing"},
      {"Smooths jagged edges after the frame is drawn. Extreme is softer but cleaner.",
       "Suaviza bordas serrilhadas ap\xC3\xB3s o quadro ser desenhado. Extremo \xC3\xA9 mais suave e limpo."},
      {"FXAA Extreme", "FXAA Extremo"},
      {"Multisampling", "Multisampling"},
      {"Disable multisampling for better performance, use the original 2x MSAA, or select 4x MSAA for "
       "compatibility.",
       "Desative a multiamostragem para melhorar o desempenho, utilize o MSAA 2x original ou selecione MSAA 4x para "
       "compatibilidade."},
      {"4\xC3\x97 MSAA (Compatibility)", "4\xC3\x97 MSAA (Compatibilidade)"},
      {"Texture filtering", "Filtragem de textura"},
      {"Anisotropic filtering keeps textures sharp at oblique angles. Game leaves it to the game.",
       "A filtragem anisotr\xC3\xB3pica mant\xC3\xA9m texturas n\xC3\xADtidas em \xC3\xA2ngulos obl\xC3\xADquos. Jogo deixa no padr\xC3\xA3o do jogo."},
      {"Game", "Jogo"},
      {"Sharp HUD text", "Texto n\xC3\xADtido no HUD"},
      {"Redraws the game's text in Arial at the render resolution. Off enlarges the game's own lettering.",
       "Redesenha o texto do jogo em Arial na resolu\xC3\xA7\xC3\xA3o de renderiza\xC3\xA7\xC3\xA3o. Desligado amplia as letras originais do jogo."},

      // Gameplay page
      {"Language", "Idioma"},
      {"The language of the game, the launcher and the port's own screens. Portugu\xC3\xAAs Brasil is an unofficial translation exclusive to Crackdown Recompiled: translated text and subtitles, with the original English voices. Korean and Chinese (Traditional) also keep the English voices. Other languages show the launcher in English. Applied to the game when it starts.",
       "O idioma do jogo, do launcher e das telas pr\xC3\xB3prias do port. O Portugu\xC3\xAAs Brasil \xC3\xA9 uma tradu\xC3\xA7\xC3\xA3o n\xC3\xA3o oficial, exclusiva do Crackdown Recompiled: textos e legendas traduzidos, com as vozes originais em ingl\xC3\xAAs. Coreano e chin\xC3\xAAs (tradicional) tamb\xC3\xA9m mant\xC3\xAAm as vozes em ingl\xC3\xAAs. Nos outros idiomas o launcher fica em ingl\xC3\xAAs. Aplicado ao jogo quando ele inicia."},
      {"French",
       "Franc\xC3\xAAs"},
      {"German",
       "Alem\xC3\xA3o"},
      {"Italian",
       "Italiano"},
      {"Spanish (Spain)",
       "Espanhol (Espanha)"},
      {"Spanish (Latin America)",
       "Espanhol (Am\xC3\xA9rica Latina)"},
      {"Czech",
       "Tcheco"},
      {"Polish",
       "Polon\xC3\xAAs"},
      {"Hungarian",
       "H\xC3\xBAngaro"},
      {"Japanese",
       "Japon\xC3\xAAs"},
      {"Korean",
       "Coreano"},
      {"Chinese (Traditional)",
       "Chin\xC3\xAAs (Tradicional)"},
      {"Skip intro", "Pular introdu\xC3\xA7\xC3\xA3o"},
      {"Start directly at the title screen", "Iniciar diretamente na tela inicial"},
      {"Free Aim", "Mira Livre"},
      {"Disable automatic target lock-on while aiming.",
       "Desativa a mira autom\xC3\xA1tica em inimigos ao mirar."},
      {"Frame rate", "Taxa de quadros"},
      {"The most frames per second the game draws. Game speed stays the same at every rate; 30 is the "
       "console's own timing.",
       "M\xC3\xA1ximo de quadros por segundo desenhados. A velocidade do jogo n\xC3\xA3o muda; 30 \xC3\xA9 o padr\xC3\xA3o do console."},
      {"Frame rate in title", "Taxa de quadros no t\xC3\xADtulo"},
      {"Shows the game's frame rate in the window title: Crackdown Recompiled | FPS: 60.00",
       "Mostra a taxa de quadros no t\xC3\xADtulo da janela: Crackdown Recompiled | FPS: 60.00"},
      {"Render resolution in title", "Resolu\xC3\xA7\xC3\xA3o de renderiza\xC3\xA7\xC3\xA3o no t\xC3\xADtulo"},
      {"Shows the game's render resolution in the window title",
       "Mostra a resolu\xC3\xA7\xC3\xA3o de renderiza\xC3\xA7\xC3\xA3o no t\xC3\xADtulo da janela"},
      {"Frame counter", "Contador de quadros"},
      {"Shows the game's frame rate and frame time in the corner. F2 toggles it while playing.",
       "Mostra a taxa e o tempo de quadro no canto da tela. F2 alterna durante o jogo."},

      // Cheats page
      {"Cheats are disabled while Online Play is enabled",
       "As trapa\xC3\xA7""as ficam desativadas enquanto o jogo online est\xC3\xA1 ativado"},
      {"Cheats start with these values. F10 in the game changes them for that session only.",
       "As trapa\xC3\xA7""as iniciam com estes valores. F10 no jogo altera apenas na sess\xC3\xA3o atual."},
      {"PLAYER", "JOGADOR"},
      {"Infinite Health", "Vida Infinita"},
      {"Your character takes no damage.", "Seu personagem n\xC3\xA3o sofre dano."},
      {"Movement Speed", "Velocidade de Movimento"},
      {"How much faster your character moves on foot.", "Qu\xC3\xA3o mais r\xC3\xA1pido seu personagem corre a p\xC3\xA9."},
      {"Jump Height", "Altura do Pulo"},
      {"How much higher your character jumps.", "Qu\xC3\xA3o mais alto seu personagem pula."},
      {"No Fall Damage", "Sem Dano de Queda"},
      {"Falling does not hurt your character.", "Quedas n\xC3\xA3o causam dano ao personagem."},
      {"WEAPONS", "ARMAS"},
      {"Infinite Ammo", "Muni\xC3\xA7\xC3\xA3o Infinita"},
      {"Weapons never run out of ammunition.", "As armas nunca ficam sem muni\xC3\xA7\xC3\xA3o."},
      {"Infinite Grenades", "Granadas Infinitas"},
      {"Grenades never run out.", "As granadas nunca acabam."},
      {"VEHICLE", "VE\xC3\x8D""CULO"},
      {"Infinite Vehicle Health", "Vida Infinita de Ve\xC3\xAD""culo"},
      {"The vehicle you drive takes no damage.", "O ve\xC3\xAD""culo dirigido n\xC3\xA3o sofre dano."},
      {"Vehicle Speed", "Velocidade de Ve\xC3\xAD""culo"},
      {"How much faster the vehicle you drive goes.", "Qu\xC3\xA3o mais r\xC3\xA1pido o ve\xC3\xAD""culo anda."},
      {"MAP", "MAPA"},
      {"Agility Orbs on Map", "Orbes de Agilidade no Mapa"},
      {"Hidden Orbs on Map", "Orbes Ocultos no Mapa"},

      // Controls page
      {"Controller", "Controle"},
      {"Automatic: Xbox, PlayStation and SDL-compatible controllers work without setup.",
       "Autom\xC3\xA1tico: controles Xbox, PlayStation e compat\xC3\xADveis com SDL funcionam sem configura\xC3\xA7\xC3\xA3o."},
      {"Button prompts", "\xC3\x8D""cones de bot\xC3\xB5""es"},
      {"Button labels shown in runtime overlays. Auto follows the active controller.",
       "R\xC3\xB3tulos exibidos nas sobreposi\xC3\xA7\xC3\xB5""es. Autom\xC3\xA1tico acompanha o controle ativo."},
      {"Auto", "Autom\xC3\xA1tico"},
      {"Keyboard and mouse", "Teclado e mouse"},
      {"Use keyboard and mouse for gameplay controls together with the controller.",
       "Usar teclado e mouse para jogar junto com o controle."},
      {"Mouse sensitivity", "Sensibilidade do mouse"},
      {"How fast the mouse turns the camera.", "Velocidade com que o mouse gira a c\xC3\xA2mera."},
      {"Keyboard and mouse defaults", "Padr\xC3\xB5""es de teclado e mouse"},
      {"Restores the default keyboard controls and mouse sensitivity.",
       "Restaura os controles de teclado e sensibilidade do mouse padr\xC3\xA3o."},
      {"Put the keyboard controls and mouse sensitivity back to their defaults?",
       "Restaurar os controles de teclado e sensibilidade do mouse para o padr\xC3\xA3o?"},
      {"Keyboard and mouse controls reset to defaults.",
       "Controles de teclado e mouse restaurados para o padr\xC3\xA3o."},
      {"Keyboard controls", "Controles de teclado"},
      {"Each action takes several inputs. Click one to replace it, or add another.",
       "Cada a\xC3\xA7\xC3\xA3o aceita v\xC3\xA1rias entradas. Clique em uma para substitu\xC3\xAD-la ou adicione outra."},
      {"Vehicle controls", "Controles de ve\xC3\xAD""culos"},
      {"PC-style driving", "Dire\xC3\xA7\xC3\xA3o estilo PC"},
      {"While you drive, the keys below only drive and stop doing anything else. Controllers do not change.",
       "Enquanto voc\xC3\xAA dirige, as teclas abaixo apenas dirigem e deixam de fazer outras a\xC3\xA7\xC3\xB5""es. "
       "Os controles de videogame n\xC3\xA3o mudam."},
      {"Press a key or mouse button, or turn the wheel.",
       "Pressione uma tecla ou bot\xC3\xA3o do mouse, ou gire a roda."},
      {"Esc or controller B cancels.", "Esc ou B no controle cancela."},
      {"Unbound", "Sem tecla"},
      {"Replace", "Substituir"},
      {"+ Add", "+ Adicionar"},
      {"Clear", "Limpar"},
      {"also does", "tamb\xC3\xA9m faz"},
      {"This action already uses that input.", "Esta a\xC3\xA7\xC3\xA3o j\xC3\xA1 usa essa entrada."},
      {"Left mouse button", "Bot\xC3\xA3o esquerdo do mouse"},
      {"Right mouse button", "Bot\xC3\xA3o direito do mouse"},
      {"Middle mouse button", "Bot\xC3\xA3o do meio do mouse"},
      {"Mouse button 4", "Bot\xC3\xA3o 4 do mouse"},
      {"Mouse button 5", "Bot\xC3\xA3o 5 do mouse"},
      {"Mouse wheel up", "Roda do mouse para cima"},
      {"Mouse wheel down", "Roda do mouse para baixo"},
      {"Left bumper", "Bumper esquerdo"},
      {"Right bumper", "Bumper direito"},
      {"Left trigger", "Gatilho esquerdo"},
      {"Right trigger", "Gatilho direito"},
      {"Left stick up", "Anal\xC3\xB3gico esquerdo para cima"},
      {"Left stick down", "Anal\xC3\xB3gico esquerdo para baixo"},
      {"Left stick left", "Anal\xC3\xB3gico esquerdo para a esquerda"},
      {"Left stick right", "Anal\xC3\xB3gico esquerdo para a direita"},
      {"Left stick press", "Clique do anal\xC3\xB3gico esquerdo"},
      {"Right stick up", "Anal\xC3\xB3gico direito para cima"},
      {"Right stick down", "Anal\xC3\xB3gico direito para baixo"},
      {"Right stick left", "Anal\xC3\xB3gico direito para a esquerda"},
      {"Right stick right", "Anal\xC3\xB3gico direito para a direita"},
      {"Right stick press", "Clique do anal\xC3\xB3gico direito"},
      {"D-pad up", "Direcional para cima"},
      {"D-pad down", "Direcional para baixo"},
      {"D-pad left", "Direcional para a esquerda"},
      {"D-pad right", "Direcional para a direita"},
      {"View / Back", "Exibir / Voltar"},
      {"Jump, handbrake", "Pular, freio de m\xC3\xA3o"},
      {"Melee, hold to interact, horn", "Golpe, segure para interagir, buzina"},
      {"Switch weapon, hold to pick up", "Trocar de arma, segure para pegar"},
      {"Enter or leave a vehicle", "Entrar ou sair de um ve\xC3\xAD""culo"},
      {"Reload, zoom out", "Recarregar, afastar o zoom"},
      {"Grenade, detonator, zoom in", "Granada, detonador, aproximar o zoom"},
      {"Aim and lock on, brake and reverse", "Mirar e travar, frear e dar r\xC3\xA9"},
      {"Fire, accelerate", "Atirar, acelerar"},
      {"Move forward", "Andar para frente"},
      {"Move back", "Andar para tr\xC3\xA1s"},
      {"Move left, steer", "Andar \xC3\xA0 esquerda, virar"},
      {"Move right, steer", "Andar \xC3\xA0 direita, virar"},
      {"Jump", "Pular"},
      {"Camera", "C\xC3\xA2mera"},
      {"Rear view", "Olhar para tr\xC3\xA1s"},
      {"Map", "Mapa"},
      {"Pause", "Pausar"},
      {"Next weapon (X)", "Pr\xC3\xB3xima arma (X)"},
      {"Works only while playing", "Funciona apenas durante o jogo"},
      {"Accelerate (RT)", "Acelerar (RT)"},
      {"Brake / Reverse (LT)", "Frear / R\xC3\xA9 (LT)"},
      {"Steer left", "Virar \xC3\xA0 esquerda"},
      {"Steer right", "Virar \xC3\xA0 direita"},
      {"That key cannot be used.", "Essa tecla n\xC3\xA3o pode ser usada."},

      // Achievements page & local profile
      {"Install the game to see its achievements.", "Instale o jogo para ver suas conquistas."},
      {"This game lists no achievements.", "Este jogo n\xC3\xA3o lista conquistas."},
      {"Loading achievements...", "Carregando conquistas..."},
      {"Achievement metadata could not be loaded from the installed game files.",
       "N\xC3\xA3o foi poss\xC3\xADvel carregar os metadados de conquistas dos arquivos instalados do jogo."},
      {"Achievement metadata in the installed game files is invalid or unsupported.",
       "Os metadados de conquistas nos arquivos instalados do jogo s\xC3\xA3o inv\xC3\xA1lidos ou n\xC3\xA3o suportados."},
      {"No achievements unlocked yet.", "Nenhuma conquista desbloqueada ainda."},
      {"unlocked", "desbloqueadas"},
      {"UNLOCKED", "DESBLOQUEADA"},
      {"LOCKED", "BLOQUEADA"},
      {"Secret achievement", "Conquista secreta"},
      {"Player", "Jogador"},
      {"Player name", "Nome do jogador"},
      {"Name shown for your local Xbox profile (up to 15 bytes). Leave empty for User.",
       "Nome exibido no seu perfil local do Xbox (at\xC3\xA9 15 bytes). Deixe vazio para User."},

      // Bug Report page
      {"No personal user data is intentionally included.", "Nenhum dado pessoal \xC3""\xA9"" inclu\xC3""\xAD""do intencionalmente."},
      {"The launcher filters local paths and common secrets from the selected log. Automatic filtering cannot catch everything. Use the preview to check what will be sent.", "O launcher filtra caminhos locais e segredos comuns do log escolhido. O filtro autom\xC3""\xA1""tico n\xC3""\xA3""o detecta tudo. Confira na pr\xC3""\xA9""via o que ser\xC3""\xA1"" enviado."},
      {"1. Report the problem", "1. Descreva o problema"},
      {"2. Choose one game log", "2. Escolha um log do jogo"},
      {"3. Preview what will be sent", "3. Confira o que ser\xC3""\xA1"" enviado"},
      {"4. Send", "4. Enviar"},
      {"What were you doing, what went wrong, and does it happen every time?", "O que voc\xC3""\xAA"" estava fazendo, o que deu errado e isso acontece sempre?"},
      {"Please describe the problem, minimum 10 characters", "Descreva o problema com pelo menos 10 caracteres"},
      {"Loading Bug Report...", "Carregando a p\xC3""\xA1""gina de relat\xC3""\xB3""rios..."},
      {"Looking for the game logs.", "Procurando os logs do jogo."},
      {"The newest logs, most recent first. Only the one you choose is sent.", "Os logs mais recentes aparecem primeiro. Apenas o log escolhido ser\xC3""\xA1"" enviado."},
      {"No game log is available yet, so a report cannot be sent. Start the game once and try again.", "Ainda n\xC3""\xA3""o h\xC3""\xA1"" logs para enviar. Abra o jogo uma vez e tente novamente."},
      {"Current launcher session", "Sess\xC3""\xA3""o atual do launcher"},
      {"Current session \xC2\xB7 Launcher + gameplay", "Sess\xC3""\xA3""o atual \xC2\xB7 Launcher + jogo"},
      {"Last gameplay", "\xC3""\x9A""ltima sess\xC3""\xA3""o de jogo"},
      {"Gameplay session", "Sess\xC3""\xA3""o de jogo"},
      {"Launcher only", "Apenas launcher"},
      {"Crash detected", "Falha detectada"},
      {"Send this log", "Enviar este log"},
      {"Selected log", "Log escolhido"},
      {"Last written", "\xC3""\x9A""ltima grava\xC3""\xA7""\xC3""\xA3""o"},
      {"Size", "Tamanho"},
      {"View selected log", "Abrir log escolhido"},
      {"Attach crash report", "Anexar relat\xC3""\xB3""rio de falha"},
      {"Includes the crash dump. It holds parts of the game's memory; only the developer can read it.", "Inclui um dump com partes da mem\xC3""\xB3""ria do jogo, que podem conter dados pessoais. O filtro de privacidade n\xC3""\xA3""o se aplica ao dump."},
      {"The crash dump of this session cannot be sent, so only the log is.", "O dump desta sess\xC3""\xA3""o n\xC3""\xA3""o pode ser enviado. Apenas o log ser\xC3""\xA1"" enviado."},
      {"Preview", "Pr\xC3""\xA9""via"},
      {"Open preview", "Abrir pr\xC3""\xA9""via"},
      {"Close preview", "Fechar pr\xC3""\xA9""via"},
      {"Shows exactly what will be sent, after the privacy filter.", "Mostra exatamente o que ser\xC3""\xA1"" enviado ap\xC3""\xB3""s o filtro de privacidade."},
      {"There is no game log to send.", "N\xC3""\xA3""o h\xC3""\xA1"" log do jogo para enviar."},
      {"That log could not be read. Choose another one and try again.", "N\xC3""\xA3""o foi poss\xC3""\xAD""vel ler esse log. Escolha outro e tente novamente."},
      {"The report service is currently unavailable.", "O servi\xC3""\xA7""o de relat\xC3""\xB3""rios est\xC3""\xA1"" indispon\xC3""\xAD""vel."},
      {"Send report", "Enviar relat\xC3""\xB3""rio"},
      {"Sending...", "Enviando..."},
      {"Sends the selected log after the privacy filter is applied.", "Envia o log escolhido ap\xC3""\xB3""s aplicar o filtro de privacidade."},
      {"Uploading the crash report...", "Enviando relat\xC3""\xB3""rio de falha..."},
      {"This can take a little longer than the report itself.", "Isso pode levar um pouco mais de tempo que o pr\xC3""\xB3""prio relat\xC3""\xB3""rio."},
      {"Sending your report...", "Enviando seu relat\xC3""\xB3""rio..."},
      {"This takes a few seconds.", "Isso leva alguns segundos."},
      {"Report ID:", "ID do relat\xC3""\xB3""rio:"},
      {"Report sent successfully", "Relat\xC3""\xB3""rio enviado"},
      {"Copy report ID", "Copiar ID do relat\xC3""\xB3""rio"},
      {"Report ID copied.", "ID do relat\xC3""\xB3""rio copiado."},
      {"The report was sent, but it could not be added to My reports on this PC.", "O relat\xC3""\xB3""rio foi enviado, mas n\xC3""\xA3""o p\xC3""\xB4""de ser adicionado a Meus relat\xC3""\xB3""rios neste PC."},
      {"Checking for updates", "Procurando atualiza\xC3\xA7""\xC3\xB5""es"},
      {"Update available", "Atualiza\xC3\xA7""\xC3\xA3""o dispon\xC3\xAD""vel"},
      {"Downloading update", "Baixando atualiza\xC3\xA7""\xC3\xA3""o"},
      {"Verifying update", "Verificando atualiza\xC3\xA7""\xC3\xA3""o"},
      {"Update ready", "Atualiza\xC3\xA7""\xC3\xA3""o pronta"},
      {"Update check failed", "Falha ao procurar atualiza\xC3\xA7""\xC3\xA3""o"},
      {"Update failed", "Falha na atualiza\xC3\xA7""\xC3\xA3""o"},
      {"Release notes", "Notas da vers\xC3\xA3""o"},
      {"Contacting GitHub...", "Contatando o GitHub..."},
      {"Version %s is available", "A vers\xC3\xA3""o %s est\xC3\xA1"" dispon\xC3\xAD""vel"},
      {"You are using %s", "Voc\xC3\xAA"" est\xC3\xA1"" usando a %s"},
      {"UPDATE NOW", "ATUALIZAR AGORA"},
      {"Automatic installation is not available.", "A instala\xC3\xA7""\xC3\xA3""o autom\xC3\xA1""tica n\xC3\xA3""o est\xC3\xA1"" dispon\xC3\xAD""vel."},
      {"Checking the download and preparing the files.", "Verificando o download e preparando os arquivos."},
      {"Version %s is ready. The launcher will restart.", "A vers\xC3\xA3""o %s est\xC3\xA1"" pronta. O launcher vai reiniciar."},
      {"RESTART TO UPDATE", "REINICIAR E ATUALIZAR"},
      {"RETRY", "TENTAR DE NOVO"},
      {"Try again in %s min", "Tente de novo em %s min"},
      {"Try again in %s s", "Tente de novo em %s s"},
      {"GitHub is temporarily limiting update checks from this network. You can keep playing.", "O GitHub est\xC3\xA1"" limitando temporariamente as consultas desta rede. Voc\xC3\xAA"" pode jogar normalmente."},
      {"GitHub refused the update check (HTTP 403). You can keep playing.", "O GitHub recusou a consulta de atualiza\xC3\xA7""\xC3\xA3""o (HTTP 403). Voc\xC3\xAA"" pode jogar normalmente."},
      {"Could not reach GitHub. Check your internet connection. Offline and LAN play still work.", "Sem acesso ao GitHub. Verifique sua internet. O jogo offline e em LAN continua funcionando."},
      {"GitHub took too long to answer. Try again later.", "O GitHub demorou demais para responder. Tente mais tarde."},
      {"GitHub is temporarily unavailable. Try again later.", "O GitHub est\xC3\xA1"" temporariamente indispon\xC3\xAD""vel. Tente mais tarde."},
      {"The update check failed. Try again later.", "N\xC3\xA3""o foi poss\xC3\xAD""vel procurar atualiza\xC3\xA7""\xC3\xA3""o. Tente mais tarde."},
      {"GitHub sent an update answer the launcher could not read.", "O GitHub enviou uma resposta que o launcher n\xC3\xA3""o conseguiu ler."},
      {"curl is needed to download. Install it with your package manager.", "O curl \xC3\xA9 necess\xC3\xA1rio para baixar. Instale-o com o gerenciador de pacotes."},
      {"The latest release has no package for this system yet.", "A vers\xC3\xA3o mais recente ainda n\xC3\xA3o tem um pacote para este sistema."},
      {"The update package address is not secure.", "O endere\xC3\xA7o do pacote de atualiza\xC3\xA7\xC3\xA3o n\xC3\xA3o \xC3\xA9 seguro."},
      {"The update package has an invalid size.", "O pacote de atualiza\xC3\xA7\xC3\xA3o tem um tamanho inv\xC3\xA1lido."},
      {"The checksum address is not secure.", "O endere\xC3\xA7o do checksum n\xC3\xA3o \xC3\xA9 seguro."},
      {"The update address is not secure.", "O endere\xC3\xA7o de atualiza\xC3\xA7\xC3\xA3o n\xC3\xA3o \xC3\xA9 seguro."},
      {"The update check was cancelled.", "A procura por atualiza\xC3\xA7\xC3\xA3o foi cancelada."},
      {"This build's version could not be read.", "N\xC3\xA3o foi poss\xC3\xADvel ler a vers\xC3\xA3o instalada."},
      {"The update check could not start.", "N\xC3\xA3o foi poss\xC3\xADvel iniciar a procura por atualiza\xC3\xA7\xC3\xA3o."},
      {"The update check failed.", "N\xC3\xA3o foi poss\xC3\xADvel procurar atualiza\xC3\xA7\xC3\xA3o."},
      {"Automatic installation is not available in this build.", "A instala\xC3\xA7\xC3\xA3o autom\xC3\xA1tica n\xC3\xA3o est\xC3\xA1 dispon\xC3\xADvel nesta vers\xC3\xA3o."},
      {"The published checksum file does not match its own digest.", "O arquivo de checksum publicado n\xC3\xA3o confere com o seu pr\xC3\xB3prio digest."},
      {"The published checksum file is not valid.", "O arquivo de checksum publicado n\xC3\xA3o \xC3\xA9 v\xC3\xA1lido."},
      {"The release does not provide a trusted SHA-256 checksum.", "A vers\xC3\xA3o n\xC3\xA3o oferece um checksum SHA-256 confi\xC3\xA1vel."},
      {"The update download is incomplete.", "O download da atualiza\xC3\xA7\xC3\xA3o est\xC3\xA1 incompleto."},
      {"The downloaded update does not match its SHA-256 checksum.", "A atualiza\xC3\xA7\xC3\xA3o baixada n\xC3\xA3o confere com o checksum SHA-256."},
      {"The update download could not start.", "N\xC3\xA3o foi poss\xC3\xADvel iniciar o download da atualiza\xC3\xA7\xC3\xA3o."},
      {"The update download failed.", "O download da atualiza\xC3\xA7\xC3\xA3o falhou."},
      {"The update helper is missing from this installation.", "O programa de atualiza\xC3\xA7\xC3\xA3o n\xC3\xA3o est\xC3\xA1 nesta instala\xC3\xA7\xC3\xA3o."},
      {"Cannot write the update manifest.", "N\xC3\xA3o foi poss\xC3\xADvel gravar o manifesto da atualiza\xC3\xA7\xC3\xA3o."},
      {"Cannot write the update job.", "N\xC3\xA3o foi poss\xC3\xADvel gravar a tarefa de atualiza\xC3\xA7\xC3\xA3o."},
      {"Cannot find a temporary folder for the update.", "N\xC3\xA3o foi encontrada uma pasta tempor\xC3\xA1ria para a atualiza\xC3\xA7\xC3\xA3o."},
      {"Cannot find a free temporary folder for the update.", "N\xC3\xA3o h\xC3\xA1 uma pasta tempor\xC3\xA1ria livre para a atualiza\xC3\xA7\xC3\xA3o."},
      {"The update workspace cannot be inside the installation.", "A pasta de trabalho da atualiza\xC3\xA7\xC3\xA3o n\xC3\xA3o pode ficar dentro da instala\xC3\xA7\xC3\xA3o."},
      {"Cannot create the update workspace.", "N\xC3\xA3o foi poss\xC3\xADvel criar a pasta de trabalho da atualiza\xC3\xA7\xC3\xA3o."},
      {"Automatic updates are only available in the Linux AppImage build.", "A atualiza\xC3\xA7\xC3\xA3o autom\xC3\xA1tica s\xC3\xB3 est\xC3\xA1 dispon\xC3\xADvel na vers\xC3\xA3o AppImage para Linux."},
      {"The downloaded AppImage or the installed AppImage is missing.", "A AppImage baixada ou a instalada n\xC3\xA3o foi encontrada."},
      {"Cannot find a free temporary name next to the installed AppImage.", "N\xC3\xA3o h\xC3\xA1 um nome tempor\xC3\xA1rio livre ao lado da AppImage instalada."},
      {"Cannot write the updated AppImage next to the installed one.", "N\xC3\xA3o foi poss\xC3\xADvel gravar a nova AppImage ao lado da instalada."},
      {"Cannot read the installed AppImage.", "N\xC3\xA3o foi poss\xC3\xADvel ler a AppImage instalada."},
      {"Cannot make the updated AppImage executable.", "N\xC3\xA3o foi poss\xC3\xADvel tornar a nova AppImage execut\xC3\xA1vel."},
      {"The updated AppImage could not be verified.", "N\xC3\xA3o foi poss\xC3\xADvel verificar a nova AppImage."},
      {"Cannot back up the installed AppImage.", "N\xC3\xA3o foi poss\xC3\xADvel fazer backup da AppImage instalada."},
      {"Cannot replace the installed AppImage.", "N\xC3\xA3o foi poss\xC3\xADvel substituir a AppImage instalada."},
      {"Cannot read the downloaded update.", "N\xC3\xA3o foi poss\xC3\xADvel ler a atualiza\xC3\xA7\xC3\xA3o baixada."},
      {"The downloaded update is too large.", "A atualiza\xC3\xA7\xC3\xA3o baixada \xC3\xA9 grande demais."},
      {"Cannot create the update staging folder.", "N\xC3\xA3o foi poss\xC3\xADvel criar a pasta de prepara\xC3\xA7\xC3\xA3o da atualiza\xC3\xA7\xC3\xA3o."},
      {"The downloaded update is not a valid ZIP archive.", "A atualiza\xC3\xA7\xC3\xA3o baixada n\xC3\xA3o \xC3\xA9 um arquivo ZIP v\xC3\xA1lido."},
      {"The update archive is damaged.", "O arquivo de atualiza\xC3\xA7\xC3\xA3o est\xC3\xA1 danificado."},
      {"The update archive is empty.", "O arquivo de atualiza\xC3\xA7\xC3\xA3o est\xC3\xA1 vazio."},
      {"Could not start the download.", "N\xC3\xA3o foi poss\xC3\xADvel iniciar o download."},
      {"Could not reach the server. Check your internet connection and try again.", "N\xC3\xA3o foi poss\xC3\xADvel acessar o servidor. Verifique sua internet e tente novamente."},
      {"The download was interrupted.", "O download foi interrompido."},
      {"The download failed. Check your internet connection and try again.", "O download falhou. Verifique sua internet e tente novamente."},
      {"The download could not be saved.", "N\xC3\xA3o foi poss\xC3\xADvel salvar o download."},
      {"The server took too long to answer.", "O servidor demorou demais para responder."},
      {"Could not reach the report service. Your draft was kept.", "N\xC3""\xA3""o foi poss\xC3""\xAD""vel acessar o servi\xC3""\xA7""o. Seu rascunho foi mantido."},
      {"The report was not sent", "O relat\xC3""\xB3""rio n\xC3""\xA3""o foi enviado"},
      {"My reports", "Meus relat\xC3""\xB3""rios"},
      {"Refresh", "Atualizar"},
      {"Checking...", "Verificando..."},
      {"Only reports sent from this PC are listed here.", "A lista mostra apenas relat\xC3""\xB3""rios enviados deste PC."},
      {"No reports sent from this PC", "Nenhum relat\xC3""\xB3""rio enviado deste PC"},
      {"Could not check for updates. The last known status is shown.", "N\xC3""\xA3""o foi poss\xC3""\xAD""vel verificar atualiza\xC3""\xA7""\xC3""\xB5""es. Veja o \xC3""\xBA""ltimo status conhecido."},
      {"Sending not confirmed", "Envio n\xC3""\xA3""o confirmado"},
      {"Retry send", "Tentar enviar novamente"},
      {"View details", "Ver detalhes"},
      {"Hide details", "Ocultar detalhes"},
      {"New reply", "Nova resposta"},
      {"A report has a new reply", "Um relat\xC3""\xB3""rio recebeu uma resposta"},
      {"A report has an update", "Um relat\xC3""\xB3""rio foi atualizado"},
      {"The developer replied to one of your reports.", "O desenvolvedor respondeu a um dos seus relat\xC3""\xB3""rios."},
      {"Its status changed since you last looked.", "O status mudou desde a \xC3""\xBA""ltima vez que voc\xC3""\xAA"" viu."},
      {"Show", "Mostrar"},
      {"Message from developer", "Mensagem do desenvolvedor"},
      {"Report ID", "ID do relat\xC3""\xB3""rio"},
      {"Submitted", "Envio"},
      {"Description", "Descri\xC3""\xA7""\xC3""\xA3""o"},
      {"Game build", "Vers\xC3""\xA3""o do jogo"},
      {"Launcher version", "Vers\xC3""\xA3""o do launcher"},
      {"Status", "Status"},
      {"Status updated", "Atualiza\xC3""\xA7""\xC3""\xA3""o de status"},
      {"Fixed in version", "Corrigido na vers\xC3""\xA3""o"},
      {"New", "Novo"},
      {"Investigating", "Em investiga\xC3""\xA7""\xC3""\xA3""o"},
      {"Awaiting player test", "Aguardando teste do jogador"},
      {"Fixed", "Corrigido"},
      {"Cannot reproduce", "N\xC3""\xA3""o reproduzido"},
      {"Duplicate", "Duplicado"},
      {"Closed", "Fechado"},
      {"Updated", "Atualizado"},
      {"No longer available", "Indispon\xC3""\xAD""vel"},
      {"Did this fix the issue?", "Isso resolveu o problema?"},
      {"Yes, fixed", "Sim, resolveu"},
      {"No, still happening", "N\xC3""\xA3""o, ainda acontece"},
      {"Sending your answer...", "Enviando sua resposta..."},
      {"You confirmed that this issue is fixed", "Voc\xC3""\xAA"" confirmou que o problema foi resolvido"},
      {"You reported that the issue is still happening", "Voc\xC3""\xAA"" informou que o problema ainda acontece"},
      {"Send a new report with the log of a session where it happened, so the developer gets fresh details.", "Envie um novo relat\xC3""\xB3""rio com o log de uma sess\xC3""\xA3""o em que o problema aconteceu para compartilhar detalhes atualizados."},
      {"Send a new report", "Enviar novo relat\xC3""\xB3""rio"},
      {"Loading...", "Carregando..."},
      {"Hide report", "Ocultar relat\xC3""\xB3""rio"},
      {"What was sent", "O que foi enviado"},
      {"Remove from this PC", "Remover deste PC"},
      {"Remove this report from this PC?", "Remover este relat\xC3""\xB3""rio deste PC?"},
      {"Remove", "Remover"},
      {"Removes it from this list only. The report stays with the developer.", "Remove apenas desta lista. O relat\xC3""\xB3""rio continua com o desenvolvedor."},
      {"This report is no longer available online.", "Este relat\xC3""\xB3""rio n\xC3""\xA3""o est\xC3""\xA1"" mais dispon\xC3""\xAD""vel online."},
      {"Could not load the report.", "N\xC3""\xA3""o foi poss\xC3""\xAD""vel carregar o relat\xC3""\xB3""rio."},
      {"Crash dump", "Dump de falha"},
      {"Resume the crash dump upload.", "Retome o envio do dump de falha."},
      {"Retry upload", "Retomar envio"},
      {"Hide this result.", "Ocultar este resultado."},
      {"Dismiss", "Dispensar"},
      {"Close", "Fechar"},
      {"Environment", "Ambiente"},
      {"Log file", "Arquivo de log"},
      {"Choose a session or crash log to summarize. Local paths are sanitized before copying.",
       "Escolha um log de sess\xC3\xA3o ou crash para resumir. Caminhos locais s\xC3\xA3o higienizados antes de copiar."},
      {"No logs found yet.", "Nenhum log encontrado ainda."},
      {"Refresh logs", "Atualizar logs"},
      {"Copy bug report summary", "Copiar resumo do relat\xC3\xB3rio"},
      {"Bug report summary copied to clipboard.", "Resumo do relat\xC3\xB3rio copiado para a \xC3\xA1rea de transfer\xC3\xAAncia."},
      {"Open GitHub Issues", "Abrir Issues no GitHub"},
      {"Create a new issue on GitHub and paste the copied summary along with your log file.",
       "Crie uma nova issue no GitHub e cole o resumo copiado junto com o arquivo de log."},
      {"Sanitized log preview", "Pr\xC3\xA9via higienizada do log"},
      {"Personal folders and user paths are masked automatically in the summary below.",
       "Pastas pessoais e caminhos de usu\xC3\xA1rio s\xC3\xA3o mascarados automaticamente no resumo abaixo."},

      // About page
      {"This open source PC port is maintained and developed in my free time. If you enjoy the project and would "
       "like to support its continued development, you can sponsor my work on GitHub.",
       "Este port de c\xC3\xB3""digo aberto para PC \xC3\xA9 mantido e desenvolvido no meu tempo livre. Se voc\xC3\xAA curte o "
       "projeto e quiser apoiar seu desenvolvimento cont\xC3\xADnuo, pode patrocinar meu trabalho no GitHub."},
      {"Support is completely optional and helps support ongoing improvements and future projects.",
       "O apoio \xC3\xA9 totalmente opcional e ajuda a manter melhorias cont\xC3\xADnuas e futuros projetos."},
      {"Crackdown for Xbox 360, statically recompiled to run natively on PC with the ReXGlue SDK. No game code or "
       "assets are included: the game runs from your own game files.",
       "Crackdown de Xbox 360, recompilado estaticamente para rodar nativamente no PC com o ReXGlue SDK. Nenhum "
       "c\xC3\xB3""digo ou arquivo do jogo est\xC3\xA1 inclu\xC3\xAD""do: o jogo roda a partir dos seus pr\xC3\xB3prios arquivos."},
      {"Where the game data is read from.", "De onde os dados do jogo s\xC3\xA3o lidos."},
      {"Open game folder", "Abrir pasta do jogo"},
      {"Saves and settings", "Saves e configura\xC3\xA7\xC3\xB5""es"},
      {"A folder given with --user_data_root.", "Pasta informada via --user_data_root."},
      {"Saves, settings and caches live next to the program. Copy this folder to move them.",
       "Saves, configura\xC3\xA7\xC3\xB5""es e caches ficam junto ao programa. Copie esta pasta para mov\xC3\xAA-los."},
      {"Open user folder", "Abrir pasta do usu\xC3\xA1rio"},
      {"Settings file", "Arquivo de configura\xC3\xA7\xC3\xB5""es"},
      {"Your launcher choices, as plain text. Loaded after crackdown.toml.",
       "Suas escolhas do launcher em texto simples. Carregado ap\xC3\xB3s crackdown.toml."},
      {"Show settings file", "Mostrar arquivo de configura\xC3\xA7\xC3\xB5""es"},
      {"Diagnostics", "Diagn\xC3\xB3""sticos"},
      {"Detailed logging", "Log detalhado"},
      {"Keeps logs for normal sessions. Crash diagnostics are always preserved.",
       "Mant\xC3\xA9m logs de sess\xC3\xB5""es normais. Diagn\xC3\xB3""sticos de crash s\xC3\xA3o sempre preservados."},
      {"Logs folder", "Pasta de logs"},
      {"Open the folder containing session and crash logs",
       "Abre a pasta com logs de sess\xC3\xA3o e relat\xC3\xB3rios de crash"},
      {"Open logs folder", "Abrir pasta de logs"},
      {"Port version", "Vers\xC3\xA3o do port"},
      {"Runtime", "Runtime"},
      {"Libraries", "Bibliotecas"},
      {"Repository", "Reposit\xC3\xB3rio"},
      {"Licenses", "Licen\xC3\xA7""as"},
      {"Third-party open-source licenses bundled with this port.",
       "Licen\xC3\xA7""as de c\xC3\xB3""digo aberto de terceiros inclu\xC3\xAD""das neste port."},
      {"Open licenses", "Abrir licen\xC3\xA7""as"},
      {"Credits", "Cr\xC3\xA9""ditos"},
      {"This Crackdown version is not supported yet.",
       "Esta vers\xC3\xA3o do Crackdown ainda n\xC3\xA3o \xC3\xA9"" suportada."},
      {"A diagnostic report has been generated. Open Bug Report and send the log so support for this version can be investigated.",
       "Um relat\xC3\xB3""rio de diagn\xC3\xB3""stico foi gerado. Abra Reportar Bug e envie o log para que o suporte a esta vers\xC3\xA3o possa ser investigado."},
      {"Copy diagnostic report", "Copiar relat\xC3\xB3""rio de diagn\xC3\xB3""stico"},
      {"Diagnostic report copied to clipboard.",
       "Relat\xC3\xB3""rio de diagn\xC3\xB3""stico copiado para a \xC3\xA1""rea de transfer\xC3\xAA""ncia."},
      {"English",
       "Ingl\xC3\xAAs"},
      {"Recommended for 1440p",
       "Recomendado para 1440p"},
      {"No compatible GPU adapter found",
       "Nenhuma placa de v\xC3\xAD""deo compat\xC3\xADvel encontrada"},
      {"Free-For-All Pack needs Title Update 6. Install Title Update 6 or remove the pack.",
       "O Free-For-All Pack precisa do Title Update 6. Instale o Title Update 6 ou remova o pacote."},
      {"Open the folder containing the diagnostic log",
       "Abre a pasta que cont\xC3\xA9m o log de diagn\xC3\xB3stico"},
      {"No game folder was given: start the game with --game_data_root.",
       "Nenhuma pasta do jogo foi informada: inicie o jogo com --game_data_root."},
      {"Title ID: 4D5307DC. No game files are included with this port: the installer copies them (about 6 GB) from your own Crackdown disc image or from a folder with the disc's contents. You can also drop one on this window.",
       "Title ID: 4D5307DC. Nenhum arquivo do jogo acompanha este port: o instalador os copia (cerca de 6 GB) da sua pr\xC3\xB3pria imagem de disco do Crackdown ou de uma pasta com o conte\xC3\xBA""do do disco. Voc\xC3\xAA tamb\xC3\xA9m pode arrastar um deles para esta janela."},
      {"Select the folder with the Crackdown disc contents",
       "Selecione a pasta com o conte\xC3\xBA""do do disco do Crackdown"},
      {"Select your Crackdown disc image",
       "Selecione sua imagem de disco do Crackdown"},
      {"Xbox 360 disc image",
       "Imagem de disco do Xbox 360"},
      {"Reading the game files...",
       "Lendo os arquivos do jogo..."},
      {"Install failed: %s",
       "Falha na instala\xC3\xA7\xC3\xA3o: %s"},
      {"Removal failed: %s",
       "Falha na remo\xC3\xA7\xC3\xA3o: %s"},
      {"Display %s",
       "Tela %s"},
      {"Display %s (primary)",
       "Tela %s (principal)"},
      {"Display %s (not connected)",
       "Tela %s (n\xC3\xA3o conectada)"},
      {"Detecting graphics hardware...",
       "Detectando o hardware gr\xC3\xA1""fico..."},
      {"Configured GPU (%s) is unavailable; using %s until you select another card.",
       "A GPU configurada (%s) n\xC3\xA3o est\xC3\xA1 dispon\xC3\xADvel; usando %s at\xC3\xA9 voc\xC3\xAA escolher outra placa."},
      {"Could not detect a compatible GPU adapter.",
       "N\xC3\xA3o foi poss\xC3\xADvel detectar uma placa de v\xC3\xAD""deo compat\xC3\xADvel."},
      {"Retry detection",
       "Detectar novamente"},
      {"Marks uncollected agility orbs on the minimap, and on the pause menu's map too if you choose.",
       "Marca os Orbes de Agilidade n\xC3\xA3o coletados no minimapa e, se voc\xC3\xAA quiser, tamb\xC3\xA9m no mapa do menu de pausa."},
      {"Marks uncollected hidden orbs on the minimap, and on the pause menu's map too if you choose.",
       "Marca os Orbes Ocultos n\xC3\xA3o coletados no minimapa e, se voc\xC3\xAA quiser, tamb\xC3\xA9m no mapa do menu de pausa."},
      {"Minimap",
       "Minimapa"},
      {"Minimap + World",
       "Minimapa + Mundo"},
      {"Controls how the rendered image fits a window or display with a different aspect ratio.",
       "Controla como a imagem renderizada se ajusta a uma janela ou tela com outra propor\xC3\xA7\xC3\xA3o."},
      {"The description is too short.",
       "A descri\xC3\xA7\xC3\xA3o est\xC3\xA1 curta demais."},
      {"The description is too long.",
       "A descri\xC3\xA7\xC3\xA3o est\xC3\xA1 longa demais."},
      {"Enter a description first.",
       "Escreva uma descri\xC3\xA7\xC3\xA3o primeiro."},
      {"The report could not be saved on this PC. Your draft was kept.",
       "N\xC3\xA3o foi poss\xC3\xADvel salvar o relat\xC3\xB3rio neste PC. Seu rascunho foi mantido."},
      {"The update helper is missing from this installation. Reinstall this release to enable automatic updates.",
       "O auxiliar de atualiza\xC3\xA7\xC3\xA3o n\xC3\xA3o est\xC3\xA1 nesta instala\xC3\xA7\xC3\xA3o. Reinstale esta vers\xC3\xA3o para ativar as atualiza\xC3\xA7\xC3\xB5""es autom\xC3\xA1ticas."},
      {"Automatic installation is available in the AppImage build.",
       "A instala\xC3\xA7\xC3\xA3o autom\xC3\xA1tica est\xC3\xA1 dispon\xC3\xADvel na vers\xC3\xA3o AppImage."},
      {"Copying the game files",
       "Copiando os arquivos do jogo"},
      {"Verifying the copy",
       "Verificando a c\xC3\xB3pia"},
      {"Finishing",
       "Finalizando"},
      {"Reading the package",
       "Lendo o pacote"},
      {"Installing",
       "Instalando"},
      {"Game installed",
       "Jogo instalado"},
      {"Press Play to start the game.",
       "Clique em Jogar para iniciar o jogo."},
      {"Install cancelled",
       "Instala\xC3\xA7\xC3\xA3o cancelada"},
      {"The game files were not changed.",
       "Os arquivos do jogo n\xC3\xA3o foram alterados."},
      {"Nothing selected",
       "Nada selecionado"},
      {"Choose the Crackdown disc image (.iso), or the folder that holds the files extracted from the disc.",
       "Escolha a imagem de disco do Crackdown (.iso) ou a pasta com os arquivos extra\xC3\xAD""dos do disco."},
      {"Not a Crackdown disc",
       "N\xC3\xA3o \xC3\xA9 um disco do Crackdown"},
      {"This port works with one release of Crackdown, the original game disc. The selected files are a different version.",
       "Este port funciona com uma \xC3\xBAnica edi\xC3\xA7\xC3\xA3o do Crackdown, o disco original do jogo. Os arquivos selecionados s\xC3\xA3o de outra vers\xC3\xA3o."},
      {"Game files missing",
       "Arquivos do jogo ausentes"},
      {"The selected disc image or folder does not hold every file the game needs, or a file is cut short. Check that the copy or download finished, then try again.",
       "A imagem de disco ou pasta selecionada n\xC3\xA3o cont\xC3\xA9m todos os arquivos de que o jogo precisa, ou algum arquivo est\xC3\xA1 incompleto. Confira se a c\xC3\xB3pia ou o download terminou e tente de novo."},
      {"Not enough disk space",
       "Espa\xC3\xA7o em disco insuficiente"},
      {"The install needs room for a full copy of the game. Free up space on the drive that holds the game folder and try again.",
       "A instala\xC3\xA7\xC3\xA3o precisa de espa\xC3\xA7o para uma c\xC3\xB3pia completa do jogo. Libere espa\xC3\xA7o na unidade da pasta do jogo e tente de novo."},
      {"No game folder",
       "Sem pasta do jogo"},
      {"The folder for the game files cannot be used. Check that its parent folder exists, or choose another location.",
       "A pasta dos arquivos do jogo n\xC3\xA3o pode ser usada. Confira se a pasta acima dela existe ou escolha outro local."},
      {"Game folder not empty",
       "A pasta do jogo n\xC3\xA3o est\xC3\xA1 vazia"},
      {"The game folder already holds other files, so it was not replaced. Choose an empty folder, or move those files away.",
       "A pasta do jogo j\xC3\xA1 cont\xC3\xA9m outros arquivos, ent\xC3\xA3o ela n\xC3\xA3o foi substitu\xC3\xAD""da. Escolha uma pasta vazia ou mova esses arquivos para outro lugar."},
      {"Cannot use these folders",
       "N\xC3\xA3o \xC3\xA9 poss\xC3\xADvel usar estas pastas"},
      {"The game folder or the install work folders contain links, or the source and the game folder overlap. Nothing was changed. Choose separate, ordinary folders.",
       "A pasta do jogo ou as pastas de trabalho da instala\xC3\xA7\xC3\xA3o cont\xC3\xAAm links, ou a origem e a pasta do jogo se sobrep\xC3\xB5""em. Nada foi alterado. Escolha pastas comuns e separadas."},
      {"Could not write the game files",
       "N\xC3\xA3o foi poss\xC3\xADvel gravar os arquivos do jogo"},
      {"Check that the drive is not full or write-protected and that no other program is using the game folder, then try again. The previous game files were kept.",
       "Confira se a unidade n\xC3\xA3o est\xC3\xA1 cheia ou protegida contra grava\xC3\xA7\xC3\xA3o e se nenhum outro programa est\xC3\xA1 usando a pasta do jogo, e tente de novo. Os arquivos anteriores do jogo foram mantidos."},
      {"Install failed",
       "Falha na instala\xC3\xA7\xC3\xA3o"},
      {"Done",
       "Conclu\xC3\xAD""do"},
      {"Nothing was changed.",
       "Nada foi alterado."},
      {"Could not open the file",
       "N\xC3\xA3o foi poss\xC3\xADvel abrir o arquivo"},
      {"Check that the file exists and that it is not in use.",
       "Confira se o arquivo existe e se n\xC3\xA3o est\xC3\xA1 em uso."},
      {"Not an Xbox 360 package",
       "N\xC3\xA3o \xC3\xA9 um pacote do Xbox 360"},
      {"The selected file is not an Xbox 360 content package.",
       "O arquivo selecionado n\xC3\xA3o \xC3\xA9 um pacote de conte\xC3\xBA""do do Xbox 360."},
      {"Not a Crackdown package",
       "N\xC3\xA3o \xC3\xA9 um pacote do Crackdown"},
      {"This package is for a different game.",
       "Este pacote \xC3\xA9 de outro jogo."},
      {"Wrong Media ID",
       "Media ID incorreto"},
      {"This update is for a different release of Crackdown.",
       "Esta atualiza\xC3\xA7\xC3\xA3o \xC3\xA9 de outra edi\xC3\xA7\xC3\xA3o do Crackdown."},
      {"Unsupported package",
       "Pacote n\xC3\xA3o suportado"},
      {"This package uses a layout the installer cannot read.",
       "Este pacote usa um formato que o instalador n\xC3\xA3o l\xC3\xAA."},
      {"Package is damaged",
       "Pacote danificado"},
      {"The package is damaged or incomplete. Check the file and try again.",
       "O pacote est\xC3\xA1 danificado ou incompleto. Confira o arquivo e tente de novo."},
      {"Free up space on the drive that holds the port's data folder and try again.",
       "Libere espa\xC3\xA7o na unidade da pasta de dados do port e tente de novo."},
      {"The files could not be written. Check that the data folder is writable and not in use.",
       "N\xC3\xA3o foi poss\xC3\xADvel gravar os arquivos. Confira se a pasta de dados permite grava\xC3\xA7\xC3\xA3o e n\xC3\xA3o est\xC3\xA1 em uso."},
      {"No data folder",
       "Sem pasta de dados"},
      {"Start the game with --user_data_root to choose where DLC and updates are stored.",
       "Inicie o jogo com --user_data_root para escolher onde os DLCs e as atualiza\xC3\xA7\xC3\xB5""es ficam guardados."},
      {"The install folder is not a plain folder, so nothing was changed.",
       "A pasta de instala\xC3\xA7\xC3\xA3o n\xC3\xA3o \xC3\xA9 uma pasta comum, ent\xC3\xA3o nada foi alterado."},
      {"Not a DLC package",
       "N\xC3\xA3o \xC3\xA9 um pacote de DLC"},
      {"The selected file is not Xbox 360 Marketplace content.",
       "O arquivo selecionado n\xC3\xA3o \xC3\xA9 conte\xC3\xBA""do do Xbox 360 Marketplace."},
      {"Unsupported DLC",
       "DLC n\xC3\xA3o suportado"},
      {"This package is not one of the Crackdown packs this port supports.",
       "Este pacote n\xC3\xA3o \xC3\xA9 um dos pacotes do Crackdown suportados por este port."},
      {"Not a title update",
       "N\xC3\xA3o \xC3\xA9 uma atualiza\xC3\xA7\xC3\xA3o do t\xC3\xADtulo"},
      {"The selected file is not a Crackdown title update package.",
       "O arquivo selecionado n\xC3\xA3o \xC3\xA9 um pacote de atualiza\xC3\xA7\xC3\xA3o do Crackdown."},
      {"Unsupported title update",
       "Atualiza\xC3\xA7\xC3\xA3o n\xC3\xA3o suportada"},
      {"This port supports Title Update 6 only.",
       "Este port suporta apenas o Title Update 6."},
      {"Title Update 6 is required",
       "O Title Update 6 \xC3\xA9 necess\xC3\xA1rio"},
      {"Install Title Update 6 first, then install this pack.",
       "Instale primeiro o Title Update 6 e depois este pacote."},
      {"Title Update 6 is in use",
       "O Title Update 6 est\xC3\xA1 em uso"},
      {"This is not installed.",
       "Isto n\xC3\xA3o est\xC3\xA1 instalado."},
      {"Cannot remove this",
       "N\xC3\xA3o \xC3\xA9 poss\xC3\xADvel remover"},
      {"The installed package could not be verified, so it was left in place.",
       "N\xC3\xA3o foi poss\xC3\xADvel verificar o pacote instalado, ent\xC3\xA3o ele foi mantido."},
      {"Wrong package",
       "Pacote incorreto"},
      {"The selected package is not the one this button installs.",
       "O pacote selecionado n\xC3\xA3o \xC3\xA9 o que este bot\xC3\xA3o instala."},
      {"The selected package is not Title Update 6.",
       "O pacote selecionado n\xC3\xA3o \xC3\xA9 o Title Update 6."},
      {"The selected package is Four-Play Pack, not Free-For-All Pack.",
       "O pacote selecionado \xC3\xA9 o Four-Play Pack, n\xC3\xA3o o Free-For-All Pack."},
      {"The selected package is Free-For-All Pack, not Four-Play Pack.",
       "O pacote selecionado \xC3\xA9 o Free-For-All Pack, n\xC3\xA3o o Four-Play Pack."},
      {"The selected package is Title Update 6, not Four-Play Pack.",
       "O pacote selecionado \xC3\xA9 o Title Update 6, n\xC3\xA3o o Four-Play Pack."},
      {"The selected package is Title Update 6, not Free-For-All Pack.",
       "O pacote selecionado \xC3\xA9 o Title Update 6, n\xC3\xA3o o Free-For-All Pack."},
      {"The saved base progress cannot be restored, so your saves were left unchanged.",
       "O progresso salvo do jogo base n\xC3\xA3o pode ser restaurado, ent\xC3\xA3o seus saves n\xC3\xA3o foram alterados."},
      {"The saved TU6 progress cannot be restored, so your saves were left unchanged.",
       "O progresso salvo do TU6 n\xC3\xA3o pode ser restaurado, ent\xC3\xA3o seus saves n\xC3\xA3o foram alterados."},
      {"Your save data could not be switched to this game version. Your saves were left unchanged.",
       "N\xC3\xA3o foi poss\xC3\xADvel trocar seus saves para esta vers\xC3\xA3o do jogo. Seus saves n\xC3\xA3o foram alterados."},
      {"Optional downloadable content is not included with this port. Install it from your own Xbox 360 packages.",
       "O conte\xC3\xBA""do adicional opcional n\xC3\xA3o acompanha este port. Instale-o a partir dos seus pr\xC3\xB3prios pacotes do Xbox 360."},
      {"Your saves could not be switched",
       "N\xC3\xA3o foi poss\xC3\xADvel trocar seus saves"},
      {"Removing %s...",
       "Removendo %s..."},
      {"Installed",
       "Instalado"},
      {"Not installed",
       "N\xC3\xA3o instalado"},
      {"Install DLC...",
       "Instalar DLC..."},
      {"Select your Four-Play Pack package",
       "Selecione seu pacote do Four-Play Pack"},
      {"Not available in this build",
       "Indispon\xC3\xADvel nesta vers\xC3\xA3o"},
      {"Needs reinstalling",
       "Precisa ser reinstalado"},
      {"Remove Free-For-All Pack before removing Title Update 6.",
       "Remova o Free-For-All Pack antes de remover o Title Update 6."},
      {"Install Update...",
       "Instalar atualiza\xC3\xA7\xC3\xA3o..."},
      {"Select your Crackdown Title Update 6 package",
       "Selecione seu pacote do Title Update 6 do Crackdown"},
      {"Requires Title Update 6. Play stays unavailable until it is installed or this pack is removed.",
       "Requer o Title Update 6. Jogar fica indispon\xC3\xADvel at\xC3\xA9 que ele seja instalado ou este pacote seja removido."},
      {"Requires Title Update 6",
       "Requer o Title Update 6"},
      {"Select your Free-For-All Pack package",
       "Selecione seu pacote do Free-For-All Pack"},
      {"Xbox 360 package",
       "Pacote do Xbox 360"},
      {"Reading the package...",
       "Lendo o pacote..."},
      {"Removing...",
       "Removendo..."},
      {"%s removed.",
       "%s: remo\xC3\xA7\xC3\xA3o conclu\xC3\xAD""da."},
      {"%s installed.",
       "%s: instala\xC3\xA7\xC3\xA3o conclu\xC3\xAD""da."},
      {"Free-For-All Pack can be installed now.",
       "O Free-For-All Pack j\xC3\xA1 pode ser instalado."},
      {"Remove %s",
       "Remover %s"},
      {"Your Title Update 6 progress will be preserved.\nIf no base-game save exists, the base game will start with a new save.\nYou can install the package again later.",
       "Seu progresso no Title Update 6 ser\xC3\xA1 preservado.\nSe n\xC3\xA3o houver save do jogo base, o jogo base come\xC3\xA7""ar\xC3\xA1 com um save novo.\nVoc\xC3\xAA pode instalar o pacote de novo depois."},
      {"This removes the installed update from this PC. Your saves are not touched.\nYou can install the package again later.",
       "Isto remove a atualiza\xC3\xA7\xC3\xA3o instalada deste PC. Seus saves n\xC3\xA3o s\xC3\xA3o tocados.\nVoc\xC3\xAA pode instalar o pacote de novo depois."},
      {"This removes the installed files from this PC. Your saves are not touched.\nYou can install the package again later.",
       "Isto remove os arquivos instalados deste PC. Seus saves n\xC3\xA3o s\xC3\xA3o tocados.\nVoc\xC3\xAA pode instalar o pacote de novo depois."},
      {"CHEATS",
       "TRAPA\xC3\x87""AS"},
      {"F10 Close",
       "F10 Fechar"},
      {"Not saved to the launcher",
       "N\xC3\xA3o \xC3\xA9 salvo no launcher"},
      {"Unavailable",
       "Indispon\xC3\xADvel"},
      {"Toggle",
       "Alternar"},
      {"Back",
       "Voltar"},
      {"%d / %d unlocked",
       "%d / %d desbloqueadas"},
      {"%s / %s unlocked",
       "%s / %s desbloqueadas"},
      {"Unlock progress is saved automatically",
       "O progresso das conquistas \xC3\xA9 salvo automaticamente"},
  };
  return kTable;
}

struct TextRow {
  std::string english;
  std::string text;
};

// The online rows are `english<TAB>text` lines, kept apart because the service builds many of its messages from them.
const std::vector<TextRow>& OnlinePtBrRows() {
  static const std::vector<TextRow> rows = [] {
    std::vector<TextRow> parsed;
    const std::string_view tsv = kOnlinePtBrText;
    for (size_t start = 0; start < tsv.size();) {
      size_t end = tsv.find('\n', start);
      if (end == std::string_view::npos) {
        end = tsv.size();
      }
      const std::string_view line = tsv.substr(start, end - start);
      start = end + 1;
      const size_t tab = line.find('\t');
      if (tab != std::string_view::npos && tab > 0) {
        parsed.push_back({std::string(line.substr(0, tab)), std::string(line.substr(tab + 1))});
      }
    }
    return parsed;
  }();
  return rows;
}

const std::unordered_map<std::string_view, const char*>& OnlinePtBrTable() {
  static const auto table = [] {
    std::unordered_map<std::string_view, const char*> map;
    for (const TextRow& row : OnlinePtBrRows()) {
      map.emplace(row.english, row.text.c_str());
    }
    return map;
  }();
  return table;
}

constexpr size_t kMinPhraseBytes = 3;
constexpr size_t kMaxCachedMessages = 512;

const std::vector<const TextRow*>& PhrasesLongestFirst() {
  static const auto phrases = [] {
    std::vector<const TextRow*> rows;
    for (const TextRow& row : OnlinePtBrRows()) {
      if (row.english.size() >= kMinPhraseBytes) {
        rows.push_back(&row);
      }
    }
    std::stable_sort(rows.begin(), rows.end(),
                     [](const TextRow* a, const TextRow* b) { return a->english.size() > b->english.size(); });
    return rows;
  }();
  return phrases;
}

bool IsWordByte(char c) { return std::isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 0x80; }

bool PhraseAt(std::string_view text, size_t at, std::string_view phrase) {
  if (text.substr(at, phrase.size()) != phrase) {
    return false;
  }
  if (at > 0 && IsWordByte(text[at - 1]) && IsWordByte(phrase.front())) {
    return false;
  }
  const size_t end = at + phrase.size();
  return end == text.size() || !IsWordByte(text[end]) || !IsWordByte(phrase.back());
}

std::string ReplacePhrases(std::string_view english) {
  std::string out;
  out.reserve(english.size());
  for (size_t at = 0; at < english.size();) {
    const TextRow* match = nullptr;
    for (const TextRow* row : PhrasesLongestFirst()) {
      if (PhraseAt(english, at, row->english)) {
        match = row;
        break;
      }
    }
    if (match) {
      out += match->text;
      at += match->english.size();
    } else {
      out.push_back(english[at++]);
    }
  }
  return out;
}

}  // namespace

void SetActiveLanguage(std::string_view game_language_key) {
  g_pt_br.store(game_language_key == "pt-BR", std::memory_order_relaxed);
  const std::lock_guard<std::mutex> lock(g_language_mutex);
  g_language_key.assign(game_language_key);
}

std::string ActiveLanguageKey() {
  const std::lock_guard<std::mutex> lock(g_language_mutex);
  return g_language_key;
}

bool PortugueseBrazilSelected() { return g_pt_br.load(std::memory_order_relaxed); }

const char* Tr(const char* english) {
  if (!english || !PortugueseBrazilSelected()) {
    return english ? english : "";
  }
  const auto& table = PtBrTable();
  if (const auto it = table.find(english); it != table.end()) {
    return it->second;
  }
  const auto& online = OnlinePtBrTable();
  const auto it = online.find(english);
  return it != online.end() ? it->second : english;
}

std::string Tr(const std::string& english) { return std::string(Tr(english.c_str())); }

std::string TrMessage(const std::string& english) {
  if (!PortugueseBrazilSelected()) {
    return english;
  }
  if (const char* known = Tr(english.c_str()); known != english.c_str()) {
    return known;
  }
  static std::mutex mutex;
  static std::unordered_map<std::string, std::string> done;
  const std::lock_guard<std::mutex> lock(mutex);
  if (done.size() >= kMaxCachedMessages) {
    done.clear();
  }
  const auto [entry, added] = done.try_emplace(english);
  if (added) {
    entry->second = ReplacePhrases(english);
  }
  return entry->second;
}

std::string TrFormat(const char* pattern, std::initializer_list<std::string_view> values) {
  std::string out = Tr(pattern);
  size_t at = 0;
  for (const std::string_view value : values) {
    at = out.find("%s", at);
    if (at == std::string::npos) {
      break;
    }
    out.replace(at, 2, value);
    at += value.size();
  }
  return out;
}

}  // namespace crackdown
