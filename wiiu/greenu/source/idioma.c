#include "idioma.h"

#include <string.h>

static volatile int sIdioma = IDIOMA_ES;

static const struct
{
   const char *nombre, *clave, *locale;
} IDIOMAS[NUM_IDIOMAS] = {
   {"Español", "es", "es-MX"},
   {"English", "en", "en-US"},
   {"Português", "pt", "pt-BR"},
   {"Français", "fr", "fr-FR"},
};

// Cada fila: espanol (la clave, igual que en el codigo), ingles, portugues (Brasil), frances.
static const struct
{
   const char *es, *t[NUM_IDIOMAS - 1];
} TEXTOS[] = {
   // ---- main.c: comunes
   {"Xbox Cloud Gaming en tu Wii U",
    {"Xbox Cloud Gaming on your Wii U", "Xbox Cloud Gaming no seu Wii U", "Xbox Cloud Gaming sur ta Wii U"}},
   {"Región: %s", {"Region: %s", "Região: %s", "Région : %s"}},
   {"HOME: salir", {"HOME: quit", "HOME: sair", "HOME : quitter"}},
   {"Inicia sesión con tu cuenta de Microsoft",
    {"Sign in with your Microsoft account", "Entre com sua conta Microsoft", "Connecte-toi avec ton compte Microsoft"}},
   {"1. En tu celular o computadora abre esta página:",
    {"1. On your phone or computer, open this page:", "1. No seu celular ou computador, abra esta página:",
     "1. Sur ton téléphone ou ordinateur, ouvre cette page :"}},
   {"2. Escribe este código:", {"2. Enter this code:", "2. Digite este código:", "2. Saisis ce code :"}},
   {"Esperando a que inicies sesión. El código vence en %u:%02u.",
    {"Waiting for you to sign in. The code expires in %u:%02u.",
     "Aguardando você entrar. O código expira em %u:%02u.", "En attente de ta connexion. Le code expire dans %u:%02u."}},
   {"Tus juegos en la nube (%d)",
    {"Your cloud games (%d)", "Seus jogos na nuvem (%d)", "Tes jeux dans le cloud (%d)"}},
   {"Esta cuenta no tiene juegos para jugar en la nube. Los gratuitos (como Fortnite) y los de Xbox Game Pass "
    "Ultimate aparecen aquí.",
    {"This account has no games to play in the cloud. Free-to-play games (like Fortnite) and Xbox Game Pass "
     "Ultimate games show up here.",
     "Esta conta não tem jogos para jogar na nuvem. Os gratuitos (como Fortnite) e os do Xbox Game Pass Ultimate "
     "aparecem aqui.",
     "Ce compte n'a aucun jeu à jouer dans le cloud. Les jeux gratuits (comme Fortnite) et ceux du Xbox Game Pass "
     "Ultimate apparaissent ici."}},
   {"%d de %d", {"%d of %d", "%d de %d", "%d sur %d"}},
   {"Presiona A para intentar de nuevo",
    {"Press A to try again", "Pressione A para tentar de novo", "Appuie sur A pour réessayer"}},
   {"La primera vez puede tardar uno o dos minutos.",
    {"The first time can take a minute or two.", "Na primeira vez pode levar um ou dois minutos.",
     "La première fois, cela peut prendre une ou deux minutes."}},
   {"Presiona A para volver a la lista",
    {"Press A to go back to the list", "Pressione A para voltar à lista", "Appuie sur A pour revenir à la liste"}},
   {"Conectando el video...", {"Connecting the video...", "Conectando o vídeo...", "Connexion de la vidéo..."}},
   {"Saliendo del juego...", {"Leaving the game...", "Saindo do jogo...", "Sortie du jeu..."}},
   {"Mantén - y + para salir del juego",
    {"Hold - and + to leave the game", "Segure - e + para sair do jogo", "Maintiens - et + pour quitter le jeu"}},
   {"A: reintentar     X: cerrar sesión",
    {"A: retry     X: sign out", "A: tentar de novo     X: sair da conta", "A : réessayer     X : se déconnecter"}},
   {"B: cancelar", {"B: cancel", "B: cancelar", "B : annuler"}},
   {"A: volver", {"A: back", "A: voltar", "A : retour"}},
   {"El decodificador de video de la consola no abrió (ver el registro)",
    {"The console's video decoder did not open (see the log)",
     "O decodificador de vídeo do console não abriu (veja o registro)",
     "Le décodeur vidéo de la console ne s'est pas ouvert (voir le journal)"}},
   {"Presiona X otra vez para cerrar la sesión",
    {"Press X again to sign out", "Pressione X de novo para sair da conta", "Appuie encore sur X pour te déconnecter"}},

   // ---- main.c: lista, buscador y opciones
   {"A: jugar     Y: buscar     +: opciones",
    {"A: play     Y: search     +: options", "A: jogar     Y: buscar     +: opções",
     "A : jouer     Y : rechercher     + : options"}},
   {"A: jugar     Y: buscar     B: quitar la búsqueda     +: opciones",
    {"A: play     Y: search     B: clear search     +: options",
     "A: jogar     Y: buscar     B: limpar a busca     +: opções",
     "A : jouer     Y : rechercher     B : effacer     + : options"}},
   {"Resultados para «%s» (%d)", {"Results for «%s» (%d)", "Resultados para «%s» (%d)", "Résultats pour « %s » (%d)"}},
   {"Ningún juego coincide con «%s»",
    {"No game matches «%s»", "Nenhum jogo corresponde a «%s»", "Aucun jeu ne correspond à « %s »"}},
   {"Buscar un juego", {"Search for a game", "Buscar um jogo", "Rechercher un jeu"}},
   {"Escribe parte del nombre", {"Type part of the name", "Digite parte do nome", "Tape une partie du nom"}},
   {"Espacio", {"Space", "Espaço", "Espace"}},
   {"Borrar", {"Delete", "Apagar", "Effacer"}},
   {"Listo", {"Done", "Pronto", "OK"}},
   {"A: escribir     B: borrar     +: listo",
    {"A: type     B: delete     +: done", "A: digitar     B: apagar     +: pronto", "A : écrire     B : effacer     + : OK"}},
   {"%d juegos", {"%d games", "%d jogos", "%d jeux"}},
   {"1 juego", {"1 game", "1 jogo", "1 jeu"}},
   {"Opciones", {"Options", "Opções", "Options"}},
   {"Idioma", {"Language", "Idioma", "Langue"}},
   {"Actualizar la lista de juegos",
    {"Refresh the game list", "Atualizar a lista de jogos", "Actualiser la liste des jeux"}},
   {"Cerrar sesión", {"Sign out", "Sair da conta", "Se déconnecter"}},
   {"Presiona A otra vez para cerrar la sesión",
    {"Press A again to sign out", "Pressione A de novo para sair da conta", "Appuie encore sur A pour te déconnecter"}},
   {"A: elegir     B: volver", {"A: select     B: back", "A: escolher     B: voltar", "A : choisir     B : retour"}},
   {"Los nombres de los juegos se cargan otra vez en el nuevo idioma.",
    {"The game names are loaded again in the new language.",
     "Os nomes dos jogos são carregados de novo no novo idioma.",
     "Les noms des jeux sont rechargés dans la nouvelle langue."}},
   // ---- main.c / red.c: region (para paises donde Xbox Cloud Gaming no esta)
   {"Región", {"Region", "Região", "Région"}},
   {"Región: %s (vía %s)", {"Region: %s (via %s)", "Região: %s (via %s)", "Région : %s (via %s)"}},
   {"Automática", {"Automatic", "Automática", "Automatique"}},
   {"Estados Unidos", {"United States", "Estados Unidos", "États-Unis"}},
   {"Brasil", {"Brazil", "Brasil", "Brésil"}},
   {"Japón", {"Japan", "Japão", "Japon"}},
   {"Corea del Sur", {"South Korea", "Coreia do Sul", "Corée du Sud"}},
   {"Polonia", {"Poland", "Polônia", "Pologne"}},
   {"Para jugar desde un país donde Xbox Cloud Gaming no está disponible: Xbox verá tu conexión como si fuera de "
    "ese país. Úsala bajo tu propio riesgo.",
    {"To play from a country where Xbox Cloud Gaming is not available: Xbox will see your connection as if it were "
     "from that country. Use it at your own risk.",
     "Para jogar de um país onde o Xbox Cloud Gaming não está disponível: o Xbox verá sua conexão como se fosse "
     "desse país. Use por sua conta e risco.",
     "Pour jouer depuis un pays où Xbox Cloud Gaming n'est pas disponible : Xbox verra ta connexion comme si elle "
     "venait de ce pays. À tes risques et périls."}},
   {"Conectando con la región elegida...",
    {"Connecting to the chosen region...", "Conectando à região escolhida...", "Connexion à la région choisie..."}},
   {"A: reintentar     X: cerrar sesión     +: opciones",
    {"A: retry     X: sign out     +: options", "A: tentar de novo     X: sair da conta     +: opções",
     "A : réessayer     X : se déconnecter     + : options"}},
   {"Si vives en un país donde Xbox Cloud Gaming no está disponible, elige una región en + Opciones.",
    {"If you live in a country where Xbox Cloud Gaming is not available, choose a region in + Options.",
     "Se você mora em um país onde o Xbox Cloud Gaming não está disponível, escolha uma região em + Opções.",
     "Si tu vis dans un pays où Xbox Cloud Gaming n'est pas disponible, choisis une région dans + Options."}},
   {"Prueba otra región en + Opciones (o Automática).",
    {"Try another region in + Options (or Automatic).", "Tente outra região em + Opções (ou Automática).",
     "Essaie une autre région dans + Options (ou Automatique)."}},

   // ---- main.c: consolas (juego a distancia)
   {"Tus consolas (%d)", {"Your consoles (%d)", "Seus consoles (%d)", "Tes consoles (%d)"}},
   {"L / R: juegos en la nube", {"L / R: cloud games", "L / R: jogos na nuvem", "L / R : jeux dans le cloud"}},
   {"A: jugar a distancia", {"A: remote play", "A: jogar remotamente", "A : jouer à distance"}},
   {"A: jugar     +: opciones", {"A: play     +: options", "A: jogar     +: opções", "A : jouer     + : options"}},
   {"A: jugar     Y: buscar     L / R: tus consolas     +: opciones",
    {"A: play     Y: search     L / R: your consoles     +: options",
     "A: jogar     Y: buscar     L / R: seus consoles     +: opções",
     "A : jouer     Y : rechercher     L / R : tes consoles     + : options"}},
   {"Xbox Cloud Gaming no dejó entrar a esta cuenta, pero puedes jugar a distancia con tu Xbox: presiona L o R.",
    {"Xbox Cloud Gaming did not let this account in, but you can remote play from your Xbox: press L or R.",
     "O Xbox Cloud Gaming não deixou esta conta entrar, mas você pode jogar remotamente com seu Xbox: pressione L ou "
     "R.",
     "Xbox Cloud Gaming n'a pas laissé entrer ce compte, mais tu peux jouer à distance avec ta Xbox : appuie sur L ou "
     "R."}},
   {"Encendida", {"On", "Ligado", "Allumée"}},
   {"En reposo (se enciende sola)",
    {"Asleep (it wakes up on its own)", "Em repouso (liga sozinho)", "En veille (s'allume toute seule)"}},
   {"Apagada", {"Off", "Desligado", "Éteinte"}},
   {"Sin estado", {"Unknown state", "Estado desconhecido", "État inconnu"}},
   {"Juega en la Wii U a lo que tengas abierto en tu Xbox. La Xbox tiene que estar encendida o en reposo, con las "
    "funciones remotas activadas (Configuración > Dispositivos y conexiones > Funciones remotas).",
    {"Play on the Wii U whatever is open on your Xbox. The Xbox has to be on or asleep, with remote features turned "
     "on (Settings > Devices & connections > Remote features).",
     "Jogue no Wii U o que estiver aberto no seu Xbox. O Xbox precisa estar ligado ou em repouso, com os recursos "
     "remotos ativados (Configurações > Dispositivos e conexões > Recursos remotos).",
     "Joue sur la Wii U à ce qui est ouvert sur ta Xbox. La Xbox doit être allumée ou en veille, avec les "
     "fonctionnalités à distance activées (Paramètres > Appareils et connexions > Fonctionnalités à distance)."}},
   {"Si tu Xbox estaba en reposo, puede tardar un minuto en despertar.",
    {"If your Xbox was asleep, it can take a minute to wake up.",
     "Se o seu Xbox estava em repouso, pode levar um minuto para acordar.",
     "Si ta Xbox était en veille, elle peut mettre une minute à se réveiller."}},

   // ---- xcloud.c
   {"Sin respuesta del servidor: %s",
    {"No answer from the server: %s", "Sem resposta do servidor: %s", "Pas de réponse du serveur : %s"}},
   {"La consola dice que hoy es %s, y con esa fecha los certificados de Microsoft %s. Pon la fecha y la hora "
    "correctas en Configuración de la consola (Fecha y hora) y presiona A.",
    {"The console says today is %s, and with that date Microsoft's certificates %s. Set the correct date and time "
     "in System Settings (Date and Time) and press A.",
     "O console diz que hoje é %s, e com essa data os certificados da Microsoft %s. Ajuste a data e a hora corretas "
     "nas Configurações do Console (Data e hora) e pressione A.",
     "La console indique que nous sommes le %s, et à cette date les certificats de Microsoft %s. Règle la date et "
     "l'heure dans les Paramètres de la console (Date et heure) et appuie sur A."}},
   {"todavía no son válidos", {"are not valid yet", "ainda não são válidos", "ne sont pas encore valides"}},
   {"ya vencieron", {"have expired", "já expiraram", "ont expiré"}},
   {"La fecha de la consola está atrasada",
    {"The console's date is behind", "A data do console está atrasada", "La date de la console est en retard"}},
   {"La fecha de la consola está adelantada",
    {"The console's date is ahead", "A data do console está adiantada", "La date de la console est en avance"}},
   {"HTTP %ld, pero la respuesta no es JSON: %.120s",
    {"HTTP %ld, but the answer is not JSON: %.120s", "HTTP %ld, mas a resposta não é JSON: %.120s",
     "HTTP %ld, mais la réponse n'est pas du JSON : %.120s"}},
   {"No se pudo conectar con Microsoft",
    {"Could not connect to Microsoft", "Não foi possível conectar à Microsoft", "Impossible de se connecter à Microsoft"}},
   {"Microsoft no renovó la sesión",
    {"Microsoft did not renew the session", "A Microsoft não renovou a sessão", "Microsoft n'a pas renouvelé la session"}},
   {"Pidiendo un código para iniciar sesión...",
    {"Requesting a sign-in code...", "Pedindo um código para entrar...", "Demande d'un code de connexion..."}},
   {"No se pudo pedir el código de inicio de sesión",
    {"Could not request the sign-in code", "Não foi possível pedir o código de acesso",
     "Impossible de demander le code de connexion"}},
   {"Microsoft no mandó el código",
    {"Microsoft did not send the code", "A Microsoft não enviou o código", "Microsoft n'a pas envoyé le code"}},
   {"Falta user_code, device_code o verification_uri",
    {"Missing user_code, device_code or verification_uri", "Faltam user_code, device_code ou verification_uri",
     "Il manque user_code, device_code ou verification_uri"}},
   {"Se perdió la conexión mientras esperaba el código",
    {"The connection was lost while waiting for the code", "A conexão caiu enquanto esperava o código",
     "La connexion a été perdue en attendant le code"}},
   {"Se canceló el inicio de sesión",
    {"Sign-in was canceled", "O acesso foi cancelado", "La connexion a été annulée"}},
   {"En la página se eligió no dar permiso. Presiona A para intentar de nuevo.",
    {"Permission was declined on the page. Press A to try again.",
     "Na página foi escolhido não dar permissão. Pressione A para tentar de novo.",
     "L'autorisation a été refusée sur la page. Appuie sur A pour réessayer."}},
   {"Microsoft rechazó el inicio de sesión",
    {"Microsoft rejected the sign-in", "A Microsoft recusou o acesso", "Microsoft a refusé la connexion"}},
   {"Esta cuenta no tiene perfil de Xbox. Entra una vez a xbox.com con ella para crearlo.",
    {"This account has no Xbox profile. Sign in once at xbox.com with it to create one.",
     "Esta conta não tem perfil Xbox. Entre uma vez em xbox.com com ela para criá-lo.",
     "Ce compte n'a pas de profil Xbox. Connecte-toi une fois sur xbox.com avec ce compte pour le créer."}},
   {"Xbox Live no está disponible en el país de esta cuenta.",
    {"Xbox Live is not available in this account's country.", "A Xbox Live não está disponível no país desta conta.",
     "Xbox Live n'est pas disponible dans le pays de ce compte."}},
   {"La cuenta necesita verificar su edad en xbox.com.",
    {"The account needs to verify its age at xbox.com.", "A conta precisa verificar a idade em xbox.com.",
     "Le compte doit vérifier son âge sur xbox.com."}},
   {"Es una cuenta de menor: un adulto debe agregarla a una familia de Microsoft.",
    {"This is a child account: an adult must add it to a Microsoft family.",
     "É uma conta de menor: um adulto precisa adicioná-la a uma família Microsoft.",
     "C'est un compte enfant : un adulte doit l'ajouter à une famille Microsoft."}},
   {"Xbox Live no dio permiso a esta cuenta",
    {"Xbox Live did not authorize this account", "A Xbox Live não autorizou esta conta",
     "Xbox Live n'a pas autorisé ce compte"}},
   {"Entrando a Xbox Live...", {"Signing in to Xbox Live...", "Entrando na Xbox Live...", "Connexion à Xbox Live..."}},
   {"No se pudo entrar a Xbox Live",
    {"Could not sign in to Xbox Live", "Não foi possível entrar na Xbox Live", "Impossible de se connecter à Xbox Live"}},
   {"La respuesta no trae Token",
    {"The answer has no Token", "A resposta não traz Token", "La réponse ne contient pas de Token"}},
   {"Pidiendo permiso para Xbox Cloud Gaming...",
    {"Requesting access to Xbox Cloud Gaming...", "Pedindo acesso ao Xbox Cloud Gaming...",
     "Demande d'accès à Xbox Cloud Gaming..."}},
   {"Conectando con Xbox Cloud Gaming...",
    {"Connecting to Xbox Cloud Gaming...", "Conectando ao Xbox Cloud Gaming...", "Connexion à Xbox Cloud Gaming..."}},
   {"Xbox Cloud Gaming no dejó entrar",
    {"Xbox Cloud Gaming did not let us in", "O Xbox Cloud Gaming não deixou entrar", "Xbox Cloud Gaming a refusé l'accès"}},
   {"La respuesta no trae gsToken",
    {"The answer has no gsToken", "A resposta não traz gsToken", "La réponse ne contient pas de gsToken"}},
   {"Ninguna región por defecto: ¿Xbox Cloud Gaming no está disponible en tu país?",
    {"No default region: is Xbox Cloud Gaming unavailable in your country?",
     "Nenhuma região padrão: o Xbox Cloud Gaming não está disponível no seu país?",
     "Aucune région par défaut : Xbox Cloud Gaming n'est-il pas disponible dans ton pays ?"}},
   {"Buscando tus juegos...", {"Looking for your games...", "Procurando seus jogos...", "Recherche de tes jeux..."}},
   {"No se pudo leer la lista de juegos",
    {"Could not read the game list", "Não foi possível ler a lista de jogos", "Impossible de lire la liste des jeux"}},
   {"Leyendo los nombres de tus juegos...",
    {"Reading your game names...", "Lendo os nomes dos seus jogos...", "Lecture des noms de tes jeux..."}},
   {"Renovando tu sesión...", {"Renewing your session...", "Renovando sua sessão...", "Renouvellement de ta session..."}},
   {"Falta la sesión de Microsoft",
    {"The Microsoft session is missing", "Falta a sessão da Microsoft", "La session Microsoft est manquante"}},
   {"Cierra sesión en Opciones (+) y vuelve a entrar.",
    {"Sign out in Options (+) and sign in again.", "Saia da conta em Opções (+) e entre de novo.",
     "Déconnecte-toi dans Options (+) et reconnecte-toi."}},
   {"Microsoft no dio permiso para conectar la consola",
    {"Microsoft did not allow connecting the console", "A Microsoft não permitiu conectar o console",
     "Microsoft n'a pas autorisé la connexion de la console"}},
   {"Cerrando partidas anteriores...",
    {"Closing previous sessions...", "Fechando partidas anteriores...", "Fermeture des parties précédentes..."}},
   {"Pidiendo una consola en la nube...",
    {"Requesting a cloud console...", "Pedindo um console na nuvem...", "Demande d'une console dans le cloud..."}},
   {"Xbox no dio una consola para este juego",
    {"Xbox did not provide a console for this game", "O Xbox não forneceu um console para este jogo",
     "Xbox n'a pas fourni de console pour ce jeu"}},
   {"Se perdió la conexión con Xbox",
    {"The connection to Xbox was lost", "A conexão com o Xbox caiu", "La connexion avec Xbox a été perdue"}},
   {"La sesión quedó en estado %s.",
    {"The session ended up in state %s.", "A sessão ficou no estado %s.", "La session est restée dans l'état %s."}},
   {"Xbox no pudo preparar el juego",
    {"Xbox could not prepare the game", "O Xbox não conseguiu preparar o jogo", "Xbox n'a pas pu préparer le jeu"}},
   {"Conectando tu cuenta a la consola...",
    {"Connecting your account to the console...", "Conectando sua conta ao console...",
     "Connexion de ton compte à la console..."}},
   {"La consola en la nube no aceptó la cuenta",
    {"The cloud console did not accept the account", "O console na nuvem não aceitou a conta",
     "La console dans le cloud n'a pas accepté le compte"}},
   {"Esperando una consola libre... (%u:%02u)",
    {"Waiting for a free console... (%u:%02u)", "Esperando um console livre... (%u:%02u)",
     "En attente d'une console libre... (%u:%02u)"}},
   {"Encendiendo la consola en la nube... (%u:%02u)",
    {"Starting the cloud console... (%u:%02u)", "Ligando o console na nuvem... (%u:%02u)",
     "Démarrage de la console dans le cloud... (%u:%02u)"}},
   {"Preparando el juego (%s)... (%u:%02u)",
    {"Preparing the game (%s)... (%u:%02u)", "Preparando o jogo (%s)... (%u:%02u)",
     "Préparation du jeu (%s)... (%u:%02u)"}},
   {"La consola en la nube no estuvo lista",
    {"The cloud console was not ready", "O console na nuvem não ficou pronto", "La console dans le cloud n'était pas prête"}},
   {"Se esperaron 10 minutos. Intenta otra vez más tarde.",
    {"Waited 10 minutes. Try again later.", "Esperamos 10 minutos. Tente de novo mais tarde.",
     "10 minutes d'attente. Réessaie plus tard."}},
   {"Preparando la conexión de video...",
    {"Preparing the video connection...", "Preparando a conexão de vídeo...", "Préparation de la connexion vidéo..."}},
   {"No se pudo preparar la conexión de video",
    {"Could not prepare the video connection", "Não foi possível preparar a conexão de vídeo",
     "Impossible de préparer la connexion vidéo"}},
   {"No se pudo abrir el puerto UDP de la consola.",
    {"Could not open the console's UDP port.", "Não foi possível abrir a porta UDP do console.",
     "Impossible d'ouvrir le port UDP de la console."}},
   {"Xbox no aceptó la conexión de video",
    {"Xbox did not accept the video connection", "O Xbox não aceitou a conexão de vídeo",
     "Xbox n'a pas accepté la connexion vidéo"}},
   {"Esperando la respuesta de la consola...",
    {"Waiting for the console's answer...", "Esperando a resposta do console...",
     "En attente de la réponse de la console..."}},
   {"La consola rechazó la conexión de video",
    {"The console rejected the video connection", "O console recusou a conexão de vídeo",
     "La console a refusé la connexion vidéo"}},
   {"La consola no contestó", {"The console did not answer", "O console não respondeu", "La console n'a pas répondu"}},
   {"No llegó la respuesta SDP en 60 s.",
    {"No SDP answer arrived within 60 s.", "A resposta SDP não chegou em 60 s.", "Aucune réponse SDP en 60 s."}},
   {"La respuesta de la consola no sirve",
    {"The console's answer is not usable", "A resposta do console não serve", "La réponse de la console est inutilisable"}},
   {"La respuesta SDP no trae lo necesario (ver el registro).",
    {"The SDP answer is missing what is needed (see the log).", "A resposta SDP não traz o necessário (veja o registro).",
     "La réponse SDP ne contient pas le nécessaire (voir le journal)."}},
   {"Buscando el camino hasta la consola...",
    {"Finding a path to the console...", "Procurando o caminho até o console...",
     "Recherche d'un chemin vers la console..."}},
   {"Xbox no aceptó los candidatos ICE",
    {"Xbox did not accept the ICE candidates", "O Xbox não aceitou os candidatos ICE",
     "Xbox n'a pas accepté les candidats ICE"}},
   {"La consola no mandó por dónde conectarse",
    {"The console did not say how to connect", "O console não informou como conectar",
     "La console n'a pas indiqué comment se connecter"}},
   {"No llegaron candidatos ICE del servidor.",
    {"No ICE candidates arrived from the server.", "Não chegaram candidatos ICE do servidor.",
     "Aucun candidat ICE n'est arrivé du serveur."}},
   {"No se pudo empezar la transmisión",
    {"Could not start the stream", "Não foi possível iniciar a transmissão", "Impossible de démarrer la diffusion"}},
   {"No se pudo crear el hilo de la conexión.",
    {"Could not create the connection thread.", "Não foi possível criar a thread da conexão.",
     "Impossible de créer le thread de connexion."}},
   {"No hay sesión de Xbox", {"There is no Xbox session", "Não há sessão do Xbox", "Aucune session Xbox"}},
   {"Presiona A para volver y actualiza la lista en Opciones (+).",
    {"Press A to go back and refresh the list in Options (+).",
     "Pressione A para voltar e atualize a lista em Opções (+).",
     "Appuie sur A pour revenir et actualise la liste dans Options (+)."}},
   {"Terminó la partida", {"The game session ended", "A partida terminou", "La partie est terminée"}},
   {"No se pudo conectar el video",
    {"Could not connect the video", "Não foi possível conectar o vídeo", "Impossible de connecter la vidéo"}},
   {"Cerrando la partida...", {"Closing the game session...", "Encerrando a partida...", "Fermeture de la partie..."}},
   {"Preparando...", {"Preparing...", "Preparando...", "Préparation..."}},
   // juego a distancia (una Xbox propia)
   {"Tu Xbox", {"Your Xbox", "Seu Xbox", "Ta Xbox"}},
   {"Buscando tus consolas...", {"Looking for your consoles...", "Procurando seus consoles...", "Recherche de tes consoles..."}},
   {"Conectando con tu Xbox...", {"Connecting to your Xbox...", "Conectando ao seu Xbox...", "Connexion à ta Xbox..."}},
   {"Tu Xbox no aceptó la conexión",
    {"Your Xbox did not accept the connection", "Seu Xbox não aceitou a conexão", "Ta Xbox n'a pas accepté la connexion"}},
   {"Tu Xbox no pudo empezar la transmisión",
    {"Your Xbox could not start streaming", "Seu Xbox não conseguiu iniciar a transmissão",
     "Ta Xbox n'a pas pu démarrer la diffusion"}},
   {"Tu Xbox no aceptó la cuenta",
    {"Your Xbox did not accept the account", "Seu Xbox não aceitou a conta", "Ta Xbox n'a pas accepté le compte"}},
   {"Preparando tu Xbox... (%u:%02u)",
    {"Getting your Xbox ready... (%u:%02u)", "Preparando seu Xbox... (%u:%02u)", "Préparation de ta Xbox... (%u:%02u)"}},
   {"Tu Xbox no estuvo lista", {"Your Xbox was not ready", "Seu Xbox não ficou pronto", "Ta Xbox n'était pas prête"}},
   {"Despertando tu Xbox... (intento %d de %d)",
    {"Waking up your Xbox... (try %d of %d)", "Acordando seu Xbox... (tentativa %d de %d)",
     "Réveil de ta Xbox... (essai %d sur %d)"}},
   {"Tu Xbox se está registrando... (intento %d de %d)",
    {"Your Xbox is still registering... (try %d of %d)", "Seu Xbox está se registrando... (tentativa %d de %d)",
     "Ta Xbox est en cours d'enregistrement... (essai %d sur %d)"}},
   {"Tu Xbox no terminó de prepararse para jugar a distancia",
    {"Your Xbox never got ready for remote play", "Seu Xbox não terminou de se preparar para jogar remotamente",
     "Ta Xbox ne s'est pas préparée pour le jeu à distance"}},
   {"Apaga y vuelve a encender las funciones remotas de la Xbox (Configuración > Dispositivos y conexiones > "
    "Funciones remotas), o reiníciala, e intenta otra vez.",
    {"Turn the Xbox's remote features off and on again (Settings > Devices & connections > Remote features), or "
     "restart it, and try again.",
     "Desative e ative de novo os recursos remotos do Xbox (Configurações > Dispositivos e conexões > Recursos "
     "remotos), ou reinicie-o, e tente de novo.",
     "Désactive puis réactive les fonctionnalités à distance de la Xbox (Paramètres > Appareils et connexions > "
     "Fonctionnalités à distance), ou redémarre-la, et réessaie."}},
   {"No se pudo entrar al juego a distancia",
    {"Could not start remote play", "Não foi possível entrar no jogo remoto", "Impossible de lancer le jeu à distance"}},
   {"Revisa que la Xbox esté encendida o en reposo, con las funciones remotas activadas, y actualiza la lista en "
    "Opciones (+).",
    {"Check that the Xbox is on or asleep, with remote features turned on, and refresh the list in Options (+).",
     "Verifique se o Xbox está ligado ou em repouso, com os recursos remotos ativados, e atualize a lista em "
     "Opções (+).",
     "Vérifie que la Xbox est allumée ou en veille, avec les fonctionnalités à distance activées, et actualise la "
     "liste dans Options (+)."}},

   // ---- stream.c
   {"Xbox cerró la sesión (%s)",
    {"Xbox closed the session (%s)", "O Xbox encerrou a sessão (%s)", "Xbox a fermé la session (%s)"}},
   {"sin motivo", {"no reason given", "sem motivo", "sans raison"}},
   {"Se perdió la conexión: %s",
    {"The connection was lost: %s", "A conexão caiu: %s", "La connexion a été perdue : %s"}},
   {"El video no llegó en %d s (la conexión quedó en %s%s)",
    {"The video did not arrive within %d s (the connection stayed at %s%s)",
     "O vídeo não chegou em %d s (a conexão ficou em %s%s)",
     "La vidéo n'est pas arrivée en %d s (la connexion est restée à %s%s)"}},
   {", con respuesta del juego", {", with an answer from the game", ", com resposta do jogo", ", avec une réponse du jeu"}},

   // ---- red.c: la fecha de la consola (mismo orden de datos en todos)
   {"%d de %s de %d, %d:%02d", {"%d %s %d, %d:%02d", "%d de %s de %d, %d:%02d", "%d %s %d, %d:%02d"}},
   {"enero", {"January", "janeiro", "janvier"}},
   {"febrero", {"February", "fevereiro", "février"}},
   {"marzo", {"March", "março", "mars"}},
   {"abril", {"April", "abril", "avril"}},
   {"mayo", {"May", "maio", "mai"}},
   {"junio", {"June", "junho", "juin"}},
   {"julio", {"July", "julho", "juillet"}},
   {"agosto", {"August", "agosto", "août"}},
   {"septiembre", {"September", "setembro", "septembre"}},
   {"octubre", {"October", "outubro", "octobre"}},
   {"noviembre", {"November", "novembro", "novembre"}},
   {"diciembre", {"December", "dezembro", "décembre"}},
};

void idioma_poner(int i)
{
   sIdioma = i >= 0 && i < NUM_IDIOMAS ? i : IDIOMA_ES;
}

int idioma_actual(void)
{
   return sIdioma;
}

const char *idioma_nombre(int i)
{
   return IDIOMAS[i >= 0 && i < NUM_IDIOMAS ? i : IDIOMA_ES].nombre;
}

const char *idioma_clave(int i)
{
   return IDIOMAS[i >= 0 && i < NUM_IDIOMAS ? i : IDIOMA_ES].clave;
}

int idioma_de_clave(const char *clave)
{
   for (int i = 0; clave && i < NUM_IDIOMAS; i++) {
      if (strcmp(clave, IDIOMAS[i].clave) == 0) {
         return i;
      }
   }
   return -1;
}

const char *idioma_locale(void)
{
   return IDIOMAS[sIdioma].locale;
}

const char *T(const char *es)
{
   int i = sIdioma;
   if (i == IDIOMA_ES || !es) {
      return es;
   }
   for (unsigned k = 0; k < sizeof(TEXTOS) / sizeof(TEXTOS[0]); k++) {
      // el compilador junta los textos iguales: casi siempre basta comparar el puntero
      if (TEXTOS[k].es == es || strcmp(TEXTOS[k].es, es) == 0) {
         return TEXTOS[k].t[i - 1] ? TEXTOS[k].t[i - 1] : es;
      }
   }
   return es;
}
