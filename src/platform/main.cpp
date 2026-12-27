#include "application.h"
#include "update/process.h"

#include <SDL.h>

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#ifndef TIM_VERSION
#define TIM_VERSION "dev"
#endif

namespace {

void usage() {
    std::cout <<
        "Usage: tim-recomp [options]\n\n"
        "  --data DIR          Dossier contenant RESOURCE.MAP (défaut: .)\n"
        "  --play PUZZLE       Ouvre directement un puzzle (12 ou L12.LEV)\n"
        "  --saves DIR         Dossier de la progression et des machines enregistrées\n"
        "  --viewer            Visionneuse d'images au lieu du jeu\n"
        "  --level FILE        Visionneuse de niveau: fichier .TIM ou nom d'archive (L1.LEV)\n"
        "  --resource NAME    Ressource initiale de la visionneuse\n"
        "  --screenshot FILE   Écrit l'image affichée dans un nouveau BMP et quitte\n"
        "  --fullscreen       Démarre en plein écran (Alt+Entrée pour basculer)\n"
        "  --offline          Ne cherche jamais de mise à jour\n"
        "  --smoke-test       Initialise SDL sans données et quitte après N frames\n"
        "  --frames N         Nombre de frames du smoke test (défaut: 60)\n"
        "  --version          Affiche la version\n"
        "  --help             Affiche cette aide\n\n"
        "Visionneuse: Gauche/Droite change de ressource, Haut/Bas de palette,\n"
        "Espace change de vue; avec --level, Gauche/Droite change de pièce et\n"
        "Haut/Bas de niveau. F ou Alt+Entrée plein écran, Échap quitte.\n"
        "Manette: D-pad/stick pour naviguer, A valide, Start quitte.\n\n"
        "Jeu: clic gauche pour choisir, prendre, poser ou relier; clic droit pour le\n"
        "panneau de contrôle. Clavier: flèches, Espace ou Entrée (clic gauche), Échap\n"
        "(clic droit), Tab (zone suivante), X/Y (retourner), +/- ou Maj+flèches (taille),\n"
        "Page suivante/précédente (bac), Retour arrière (ranger), F11 (plein écran).\n"
        "U, sur le panneau de contrôle: mises à jour.\n"
        "Manette: stick ou D-pad, A clic, B ranger ou revenir, X/Y retourner, L1/R1 et\n"
        "L2/R2 taille ou bac, Start lancer/arrêter, Select panneau.\n";
}

std::string value(int& index, int argc, char** argv) {
    if (index + 1 >= argc) {
        throw std::invalid_argument(std::string("valeur manquante pour ") + argv[index]);
    }
    return argv[++index];
}

} // namespace

int main(int argc, char** argv) {
    try {
        tim::ApplicationOptions options;
        for (int i = 1; i < argc; ++i) {
            const std::string argument = argv[i];
            if (argument == "--data") {
                options.data_directory = value(i, argc, argv);
            } else if (argument == "--play") {
                options.puzzle = value(i, argc, argv);
            } else if (argument == "--saves") {
                options.save_directory = std::filesystem::path(value(i, argc, argv));
            } else if (argument == "--viewer") {
                options.viewer = true;
            } else if (argument == "--level") {
                options.level_file = std::filesystem::path(value(i, argc, argv));
            } else if (argument == "--resource") {
                options.resource_name = value(i, argc, argv);
            } else if (argument == "--screenshot") {
                options.screenshot = std::filesystem::path(value(i, argc, argv));
            } else if (argument == "--fullscreen") {
                options.fullscreen = true;
            } else if (argument == "--offline") {
                options.offline = true;
            } else if (argument == "--smoke-test") {
                options.smoke_test = true;
            } else if (argument == "--frames") {
                const auto parsed = std::stoull(value(i, argc, argv));
                if (parsed == 0 || parsed > 100000) {
                    throw std::invalid_argument("--frames doit être entre 1 et 100000");
                }
                options.frames = static_cast<std::size_t>(parsed);
            } else if (argument == "--version") {
                std::cout << "tim-recomp " << TIM_VERSION << '\n';
                return 0;
            } else if (argument == "--help" || argument == "-h") {
                usage();
                return 0;
            } else {
                throw std::invalid_argument("option inconnue: " + argument);
            }
        }
        options.version = TIM_VERSION;
        // Before an update renames it.
        options.executable = tim::current_executable();
        if (tim::run_application(options) && !tim::relaunch(options.executable, argc, argv)) {
            std::cerr << "tim-recomp: mise à jour installée, relancez le jeu.\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "tim-recomp: " << error.what() << "\nUtilisez --help pour l'aide.\n";
        return 2;
    }
}
