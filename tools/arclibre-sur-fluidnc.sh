#!/bin/sh
# Installe l'interface d'ArcLibre dans la mémoire de la carte (FluidNC) : la carte sert alors ArcLibre
# elle-même à l'adresse http://<carte>/ . Utilisable depuis n'importe quel navigateur, iPhone compris.
#
#   sh arclibre-sur-fluidnc.sh preparer            (avec Internet) télécharge et compresse ArcLibre
#   sh arclibre-sur-fluidnc.sh installer 192.168.0.1   (relié au WiFi de la carte) remplace l'interface FluidNC
#   sh arclibre-sur-fluidnc.sh restaurer 192.168.0.1   remet l'interface d'origine de FluidNC
#
# Pourquoi remplacer : la mémoire de fichiers de FluidNC fait 192 Ko ; son interface en prend 109, ArcLibre 96.
# L'interface d'origine est sauvegardée dans ./sauvegarde-carte avant tout changement.
# Variable ARCLIBRE_BASE : adresse d'où télécharger ArcLibre (par défaut, la version publiée).
set -eu

BASE="${ARCLIBRE_BASE:-https://clement78785.github.io/arclibre}"
UI="./arclibre-ui"
SAV="./sauvegarde-carte"
FILES="index.html app.css app.js"
MAX_KO=150

die() { echo "ERREUR : $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null 2>&1 || die "'$1' est introuvable (sudo dnf install $1)"; }
need curl; need gzip

cmd="${1:-}"
case "$cmd" in
  preparer)
    mkdir -p "$UI"
    total=0
    for f in $FILES; do
      curl -fsS --max-time 60 "$BASE/$f" -o "$UI/$f" || die "téléchargement de $f impossible ($BASE/$f)"
      gzip -9 -n -f "$UI/$f"
      size=$(wc -c < "$UI/$f.gz")
      total=$((total + size))
      echo "$f.gz : $((size / 1024)) Ko"
    done
    ver=$(gzip -dc "$UI/app.js.gz" | sed -n 's/.*var gr = "\([0-9.]*\)".*/\1/p' | head -1)
    echo "Version d'ArcLibre : ${ver:-inconnue}  -  total : $((total / 1024)) Ko (limite $MAX_KO Ko)"
    [ "$total" -le $((MAX_KO * 1024)) ] || die "trop gros pour la mémoire de la carte"
    echo "Prêt. Reliez-vous maintenant au WiFi de la carte, puis : sh $0 installer 192.168.0.1"
    ;;

  installer)
    ip="${2:-}"; [ -n "$ip" ] || die "usage : sh $0 installer <adresse de la carte>"
    for f in $FILES; do [ -f "$UI/$f.gz" ] || die "$UI/$f.gz absent : lancez d'abord 'sh $0 preparer'"; done
    mkdir -p "$SAV"
    echo "1/4 Sauvegarde de la configuration et de l'interface actuelles..."
    curl -fsS --max-time 20 "http://$ip/flash/config.yaml" -o "$SAV/config.yaml" \
      || die "la carte ne répond pas à http://$ip (êtes-vous sur son WiFi ?)"
    if [ ! -s "$SAV/index.html.gz" ]; then
      curl -fsS --max-time 60 "http://$ip/flash/index.html.gz" -o "$SAV/index.html.gz" \
        || die "interface actuelle introuvable sur la carte (déjà remplacée ?)"
    fi
    [ -s "$SAV/config.yaml" ] && [ -s "$SAV/index.html.gz" ] || die "sauvegarde vide, arrêt sans rien modifier"
    echo "    sauvegarde dans $SAV (config.yaml, index.html.gz)"
    echo "2/4 Suppression de l'interface FluidNC (libère la place)..."
    curl -fsS --max-time 20 -X DELETE "http://$ip/flash/index.html.gz" -o /dev/null \
      || die "suppression refusée (machine en mouvement ?)"
    echo "3/4 Envoi d'ArcLibre..."
    for f in $FILES; do
      if ! curl -fsS --max-time 120 -T "$UI/$f.gz" "http://$ip/flash/$f.gz" -o /dev/null; then
        echo "ERREUR : envoi de $f.gz impossible. Remise de l'interface d'origine : sh $0 restaurer $ip" >&2
        exit 1
      fi
      echo "    $f.gz envoyé"
    done
    echo "4/4 Vérification..."
    for f in $FILES; do
      curl -fsS --max-time 60 "http://$ip/flash/$f.gz" | cmp -s - "$UI/$f.gz" \
        || { echo "ERREUR : $f.gz diffère après envoi. Remise d'origine : sh $0 restaurer $ip" >&2; exit 1; }
    done
    echo "OK. Ouvrez http://$ip/ dans un navigateur (ArcLibre se connecte seul en WiFi)."
    ;;

  restaurer)
    ip="${2:-}"; [ -n "$ip" ] || die "usage : sh $0 restaurer <adresse de la carte>"
    [ -s "$SAV/index.html.gz" ] || die "$SAV/index.html.gz absent : réécrivez l'interface avec install-fs.sh de FluidNC (sauvegardez config.yaml avant)"
    for f in $FILES; do curl -s --max-time 20 -X DELETE "http://$ip/flash/$f.gz" -o /dev/null || true; done
    curl -fsS --max-time 120 -T "$SAV/index.html.gz" "http://$ip/flash/index.html.gz" -o /dev/null \
      || die "envoi de l'interface d'origine impossible"
    echo "Interface d'origine de FluidNC remise : http://$ip/"
    ;;

  *)
    sed -n '2,12p' "$0"
    exit 2
    ;;
esac
