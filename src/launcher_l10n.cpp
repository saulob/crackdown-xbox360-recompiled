#include "launcher_l10n.h"

#include <string_view>
#include <unordered_map>

namespace crackdown {
namespace {

bool g_pt_br = false;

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
      {"The game window's size in Windowed mode.", "Tamanho da janela do jogo no modo Janela."},
      {"Monitor", "Monitor"},
      {"The display the game opens on.", "A tela em que o jogo abre."},
      {"Aspect Ratio", "Propor\xC3\xA7\xC3\xA3o"},
      {"Sets the game's target rendering format and the Window size choices.",
       "Define o formato de renderiza\xC3\xA7\xC3\xA3o do jogo e as op\xC3\xA7\xC3\xB5""es de tamanho de janela."},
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
      {"Anti-aliasing", "Anti-aliasing"},
      {"Smooths jagged edges after the frame is drawn. Extreme is softer but cleaner.",
       "Suaviza bordas serrilhadas ap\xC3\xB3s o quadro ser desenhado. Extremo \xC3\xA9 mais suave e limpo."},
      {"FXAA Extreme", "FXAA Extremo"},
      {"Multisampling", "Multisampling"},
      {"The game draws parts of the scene with multisampling, which cannot be turned off. 2\xC3\x97 MSAA is "
       "fastest; try 4\xC3\x97 only if the 2\xC3\x97 parts show graphics problems.",
       "O jogo desenha partes da cena com multisampling. 2\xC3\x97 MSAA \xC3\xA9 mais r\xC3\xA1pido; tente 4\xC3\x97 apenas se "
       "houver artefatos gr\xC3\xA1""ficos."},
      {"4\xC3\x97 MSAA (Compatibility)", "4\xC3\x97 MSAA (Compatibilidade)"},
      {"Texture filtering", "Filtragem de textura"},
      {"Anisotropic filtering keeps textures sharp at oblique angles. Game leaves it to the game.",
       "A filtragem anisotr\xC3\xB3pica mant\xC3\xA9m texturas n\xC3\xADtidas em \xC3\xA2ngulos obl\xC3\xADquos. Jogo deixa no padr\xC3\xA3o do jogo."},
      {"Game", "Jogo"},

      // Gameplay page
      {"Launcher language", "Idioma do launcher"},
      {"Language used by the launcher interface. Changes apply immediately.",
       "Idioma usado pela interface do launcher. As altera\xC3\xA7\xC3\xB5""es s\xC3\xA3o aplicadas na hora."},
      {"Game language", "Idioma do jogo"},
      {"Language", "Idioma"},
      {"The language of the game's text, from the localized files in your game data. Applied when the game starts.",
       "Idioma dos textos do jogo a partir dos arquivos localizados do disco. Aplicado ao iniciar o jogo."},
      {"Skip intro", "Pular introdu\xC3\xA7\xC3\xA3o"},
      {"Start directly at the title screen", "Iniciar diretamente na tela inicial"},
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
      {"Shows the game's frame rate in the corner. F2 toggles it while playing.",
       "Mostra a taxa de quadros no canto da tela. F2 alterna durante o jogo."},

      // Cheats page
      {"Cheats start with these values. F10 in the game changes them for that session only.",
       "As trapa\xC3\xA7""as iniciam com estes valores. F10 no jogo altera apenas na sess\xC3\xA3o atual."},
      {"PLAYER", "JOGADOR"},
      {"Infinite Health", "Vida Infinita"},
      {"Your character takes no damage.", "Seu personagem n\xC3\xA3o sofre dano."},
      {"Movement Speed", "Velocidade de Movimento"},
      {"How much faster your character moves on foot.", "Qu\xC3\xA3o mais r\xC3\xA1pido seu personagem corre a p\xC3\xA9."},
      {"Jump Height", "Altura do Pulo"},
      {"How much higher your character jumps.", "Qu\xC3\xA3o mais alto seu personagem pula."},
      {"Not available with Title Update 6.", "Indispon\xC3\xADvel com Title Update 6."},
      {"No Fall Damage", "Sem Dano de Queda"},
      {"Falling does not hurt your character.", "Quedas n\xC3\xA3o causam dano ao personagem."},
      {"WEAPONS", "ARMAS"},
      {"Infinite Ammo", "Muni\xC3\xA7\xC3\xA3o Infinita"},
      {"Weapons never run out of ammunition.", "As armas nunca ficam sem muni\xC3\xA7\xC3\xA3o."},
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
      {"Click a key, then press the new one. Esc cancels.",
       "Clique em uma tecla e pressione a nova. Esc cancela."},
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
  };
  return kTable;
}

}  // namespace

std::string_view NormalizeLauncherLanguage(std::string_view key) {
  if (key == "pt-BR" || key == "pt_BR" || key == "pt") {
    return "pt-BR";
  }
  return kDefaultLauncherLanguage;
}

void SetLauncherLanguage(std::string_view key) {
  g_pt_br = NormalizeLauncherLanguage(key) == "pt-BR";
}

std::string_view ActiveLauncherLanguage() {
  return g_pt_br ? "pt-BR" : kDefaultLauncherLanguage;
}

bool IsPortugueseBrazilActive() { return g_pt_br; }

const char* Tr(const char* english) {
  if (!english || !g_pt_br) {
    return english ? english : "";
  }
  const auto& table = PtBrTable();
  const auto it = table.find(english);
  return it != table.end() ? it->second : english;
}

std::string Tr(const std::string& english) { return std::string(Tr(english.c_str())); }

}  // namespace crackdown
