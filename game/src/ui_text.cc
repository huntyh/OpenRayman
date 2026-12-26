#include <openrayman/game/ui_text.h>

namespace openrayman::game
{
	namespace
	{
		constexpr std::array<ui_translation, std::size_t(ui_key::count)> translations{{
			{{"Sound", "Son", "Ton", "Sonido", "Audio"}},
			{{"Display", "Affichage", "Anzeige", "Pantalla", "Schermo"}},
			{{"Game", "Jeu", "Spiel", "Juego", "Gioco"}},
			{{"Back", "Retour", "Zurück", "Volver", "Indietro"}},
			{{"Music", "Musique", "Musik", "Música", "Musica"}},
			{{"Effects", "Effets", "Effekte", "Efectos", "Effetti"}},
			{{"Screen", "Écran", "Bildschirm", "Pantalla", "Schermo"}},
			{{"Mode", "Mode", "Modus", "Modo", "Modo"}},
			{{"Vsync", "Vsync", "Vsync", "Vsync", "Vsync"}},
			{{"FPS limit", "Limite FPS", "FPS-Limit", "Límite FPS", "Limite FPS"}},
			{{"Loading", "Chargement", "Ladebilder", "Carga", "Caricamento"}},
			{{"Language", "Langue", "Sprache", "Idioma", "Lingua"}},
			{{"Autosave", "Sauvegarde auto", "Autospeichern", "Autoguardado", "Salvataggio auto"}},
			{{"Visual improvements", "Améliorations visuelles", "Optische Verbesserungen", "Mejoras visuales", "Migliorie visive"}},
			{{"Cutscene skip", "Passer les cinématiques", "Szenen überspringen", "Saltar escenas", "Salta filmati"}},
			{{"Rumble", "Vibration", "Vibration", "Vibración", "Vibrazione"}},
			{{"Rumble strength", "Intensité des vibrations", "Vibrationsstärke", "Intensidad de vibración", "Intensità vibrazione"}},
			{{"Antialiasing", "Anticrénelage", "Kantenglättung", "Suavizado de bordes", "Antialiasing"}},
			{{"Renderer", "Rendu", "Renderer", "Renderizador", "Renderer"}},
			{{"Graphics", "Graphismes", "Grafik", "Gráficos", "Grafica"}},
			// French omits the circumflex on 'o' because the shipped menu font has no glyph for 0xF4 (ô).
			{{"Button prompts", "Icones de boutons", "Tastensymbole", "Iconos de botones", "Icone dei tasti"}},
			{{"HDR", "HDR", "HDR", "HDR", "HDR"}},
			{{"HDR colours", "Couleurs HDR", "HDR-Farben", "Colores HDR", "Colori HDR"}},
			{{"Options", "Options", "Optionen", "Opciones", "Opzioni"}},
			{{"Options - Sound", "Options - Son", "Optionen - Ton", "Opciones - Sonido", "Opzioni - Audio"}},
			{{"Options - Display", "Options - Affichage", "Optionen - Anzeige", "Opciones - Pantalla", "Opzioni - Schermo"}},
			{{"Options - Game", "Options - Jeu", "Optionen - Spiel", "Opciones - Juego", "Opzioni - Gioco"}},
			{{"Options - Graphics", "Options - Graphismes", "Optionen - Grafik", "Opciones - Gráficos", "Opzioni - Grafica"}},
			{{"Windowed", "Normal", "Fenster", "Ventana", "Finestra"}},
			{{"Borderless", "Sans bords", "Randlos", "Sin bordes", "Senza bordi"}},
			{{"Exclusive", "Exclusif", "Exklusiv", "Exclusiva", "Esclusivo"}},
			{{"Desktop", "Bureau", "Desktop", "Escritorio", "Desktop"}},
			{{"On", "Oui", "Ein", "Sí", "Sì"}},
			{{"Strict", "Strict", "Strikt", "Estricto", "Rigido"}},
			{{"Off", "Non", "Aus", "No", "No"}},
			{{"No save", "Sans partie", "Kein Spiel", "Sin partida", "Nessuna partita"}},
			{{"Could not save settings", "Échec de sauvegarde", "Speichern fehlgeschlagen", "Error al guardar", "Salvataggio fallito"}},
			{{"Display change failed", "Échec de l'affichage", "Anzeigefehler", "Error de pantalla", "Errore schermo"}},
			{{"Yes", "Oui", "Ja", "Sí", "Sì"}},
			{{"No", "Non", "Nein", "No", "No"}},
			{{"Cancel", "Annuler", "Abbrechen", "Cancelar", "Annulla"}},
			{{"Already exists.", "Existe déjà.", "Ist schon vorhanden.", "Ya existe.", "Esiste già."}},
			{{"Load this saved game?", "Charger cette partie?", "Dieses Spiel laden?", "¿Cargar esta partida?", "Caricare questa partita?"}},
			{{"Delete this saved game?", "Effacer cette partie?", "Dieses Spiel löschen?", "¿Borrar esta partida?", "Eliminare questa partita?"}},
			{{"Save before leaving?", "Sauvegarder avant de quitter?", "Vor dem Verlassen speichern?", "¿Guardar antes de salir?", "Salvare prima di uscire?"}},
			{{"Save before abandoning?", "Sauvegarder avant d'abandonner?", "Vor dem Verlassen speichern?", "¿Guardar antes de abandonar?", "Salvare prima di abbandonare?"}},
			{{"Abandon the current game?", "Abandonner la partie?", "Aktuelles Spiel verlassen?", "¿Abandonar la partida?", "Abbandonare la partita?"}},
			{{"Quit OpenRayman?", "Quitter OpenRayman?", "OpenRayman beenden?", "¿Salir de OpenRayman?", "Uscire da OpenRayman?"}},
			{{"Overwrite this saved game?", "Remplacer cette partie?", "Dieses Spiel überschreiben?", "¿Sobrescribir esta partida?", "Sovrascrivere la partita?"}},
			{{"Enable autosave?", "Sauvegarde auto?", "Automatisch speichern?", "¿Activar autoguardado?", "Salvataggio automatico?"}},
			{{"When this Lum is shown,", "Quand ce Lum est visible,", "Wenn dieser Lum erscheint,", "Cuando aparece este Lum,", "Quando appare questo Lum,"}},
			{{"the game is saving.", "la partie est sauvegardée.", "wird das Spiel gespeichert.", "se guarda la partida.", "la partita viene salvata."}},
			{{"Please do not turn off your system.", "N'éteignez pas votre appareil.", "Bitte das Gerät nicht ausschalten.", "No apagues el dispositivo.", "Non spegnere il dispositivo."}},
			{{"Press /O200:Enter/O-1: to continue.", "Appuyez sur /O200:Entrée/O-1: pour continuer.", "Zum Fortfahren /O200:Enter/O-1: drücken.", "Pulsa /O200:Intro/O-1: para continuar.", "Premi /O200:Invio/O-1: per continuare."}},
			{{"Saving", "Sauvegarde", "Speichern", "Guardando", "Salvataggio"}},
			{{"Type the name, then press /O200:Enter/O-1:.",
			  "Tapez le nom, puis /O200:Entrée/O-1:.",
			  "Namen tippen, dann /O200:Enter/O-1:.",
			  "Escribe el nombre y pulsa /O200:Intro/O-1:.",
			  "Digita il nome e premi /O200:Invio/O-1:."}},
			{{"English", "English", "English", "English", "English"}},
			{{"Français", "Français", "Français", "Français", "Français"}},
			{{"Español", "Español", "Español", "Español", "Español"}},
			{{"Italiano", "Italiano", "Italiano", "Italiano", "Italiano"}},
			{{"Deutsch", "Deutsch", "Deutsch", "Deutsch", "Deutsch"}},
			{{"Hold to skip", "Maintenir pour passer", "Halten, um zu überspringen", "Mantener para saltar", "Tieni premuto per saltare"}},
			{{"Restart to apply", "Redémarrez pour appliquer", "Wirkt nach einem Neustart", "Reinicia para aplicar", "Riavvia per applicare"}},
			{{"Off in Windows", "Désactivé dans Windows", "In Windows aus", "Desactivado en Windows", "Disattivato in Windows"}},
			{{"Off in the system", "Désactivé dans le système", "Im System aus", "Desactivado en el sistema", "Disattivato nel sistema"}},
			{{"Save name", "Nom de la partie", "Spielname", "Nombre de partida", "Nome della partita"}},
			// The font draws '=' as the colon. ':' has no menu glyph.
			{{"A= Add   B= Delete   Start= Done", "A= Ajouter   B= Effacer   Start= OK",
			  "A= Eingabe   B= Löschen   Start= OK", "A= Añadir   B= Borrar   Start= OK",
			  "A= Aggiungi   B= Cancella   Start= OK"}},
			{{"ABC", "ABC", "ABC", "ABC", "ABC"}},
			{{"Accents", "Accents", "Akzente", "Acentos", "Accenti"}},
			{{"Space", "Espace", "Leer", "Espacio", "Spazio"}},
			{{"Delete", "Effacer", "Löschen", "Borrar", "Cancella"}},
			{{"Done", "Valider", "Fertig", "Aceptar", "Conferma"}},
			{{"Continue", "Continuer", "Fortsetzen", "Continuar", "Continua"}},
			{{"Play", "Jouer", "Spielen", "Jugar", "Gioca"}},
			{{"Game folder", "Dossier du jeu", "Spielordner", "Carpeta del juego", "Cartella del gioco"}},
			{{"Updates", "Mises à jour", "Updates", "Actualizaciones", "Aggiornamenti"}},
			{{"Quit", "Quitter", "Beenden", "Salir", "Esci"}},
			{{"Choose the Rayman 2 folder", "Choisir le dossier Rayman 2", "Rayman 2-Ordner wählen", "Elige la carpeta de Rayman 2", "Scegli la cartella di Rayman 2"}},
			{{"Rayman 2 data not found. Try again.", "Données Rayman 2 introuvables. Réessayer.", "Rayman 2-Daten fehlen. Erneut wählen.", "No se encuentran los datos. Inténtalo de nuevo.", "Dati di Rayman 2 assenti. Riprova."}},
			{{"Could not start OpenRayman", "Impossible de lancer OpenRayman", "OpenRayman konnte nicht starten", "No se pudo iniciar OpenRayman", "Impossibile avviare OpenRayman"}},
			{{"Check for updates", "Recherche de mises à jour", "Updates suchen", "Buscar actualizaciones", "Cerca aggiornamenti"}},
			{{"Version %s is out", "Version %s disponible", "Version %s verfügbar", "Versión %s disponible", "Versione %s disponibile"}},
			{{"Open release page", "Voir la nouvelle version", "Downloadseite öffnen", "Abrir página de versión", "Apri pagina della versione"}},
			{{"Needs Vulkan", "Nécessite Vulkan", "Benötigt Vulkan", "Requiere Vulkan", "Richiede Vulkan"}}
		}};

		// The shipped font uses single-byte glyph codes, never UTF-8. Accented
		// lowercase letters have their own entries. Cedilla is composed at draw time.
		std::string encode(std::string_view text)
		{
			std::string result;
			for(std::size_t i = 0; i < text.size(); ++i) {
				auto byte = static_cast<unsigned char>(text[i]);
				if((byte == 0xC2 || byte == 0xC3) && i + 1 < text.size()) {
					byte = static_cast<unsigned char>(((byte & 0x1F) << 6) | (static_cast<unsigned char>(text[++i]) & 0x3F));
					// The menu font's accented E is in the lowercase byte slot.
					if(byte == 0xC9) byte = 0xE9;
				}
				result += char(byte);
			}
			return result;
		}
	}
	const std::array<ui_translation, std::size_t(ui_key::count)>& ui_translations() { return translations; }
	std::string ui_text(ui_key key, unsigned language, glyph_device device)
	{
		constexpr unsigned columns[] = {0, 1, 3, 4, 2};
		std::string result = encode(translations.at(std::size_t(key))[columns[language < 5 ? language : 0]]);
		if(device != glyph_device::keyboard && key == ui_key::name_pad_hint)
		{
			auto replace_label = [&](std::string_view from, glyph_icon icon) {
				if(auto pos = result.find(from); pos != std::string::npos)
					result.replace(pos, from.size(), "/g" + std::to_string(int(icon)) + ":=");
			};
			replace_label("A=", glyph_icon::south);
			replace_label("B=", glyph_icon::east);
			replace_label("Start=", glyph_icon::start);
		}
		return result;
	}
	std::string ui_language_name(unsigned language)
	{
		return ui_text(ui_key(std::size_t(ui_key::english_name) + (language < 5 ? language : 0)), 0);
	}
}
