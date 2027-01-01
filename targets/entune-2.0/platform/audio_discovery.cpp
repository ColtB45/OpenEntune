#include "audio_discovery.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

namespace {

bool deviceNodeExists(int card, int dev, char direction) {
  char path[64];
  snprintf(path, sizeof(path), "/dev/snd/pcmC%dD%d%c", card, dev, direction);
  struct stat st;
  return stat(path, &st) == 0;
}

bool parsePcmNode(const char *name, char direction, int *card, int *dev) {
  int c = -1, d = -1;
  char dir = 0;
  if (sscanf(name, "pcmC%dD%d%c", &c, &d, &dir) != 3) return false;
  if (c < 0 || d < 0 || dir != direction) return false;
  if (name[strlen(name) - 1] != direction) return false;
  *card = c;
  *dev = d;
  return true;
}

bool parseMmeDefaultOutput(int *card, int *dev, char *source, size_t srcsz) {
  FILE *f = fopen("/fs/sd0/usr/aviage/sql/mme_data.sql", "rb");
  if (!f) return false;
  char line[1024];
  bool found = false;
  int bestC = -1, bestD = -1;
  while (fgets(line, sizeof(line), f)) {
    if (!strstr(line, "outputdevices") || !strstr(line, "defaultoutput")) continue;
    const char *p = strstr(line, "snd:");
    if (!p) continue;
    p = strstr(p, "pcmC");
    if (!p) continue;
    int c = -1, d = -1;
    if (sscanf(p, "pcmC%dD%dp", &c, &d) == 2 && c >= 0 && d >= 0) {
      bestC = c;
      bestD = d;
      found = true;
      break;
    }
  }
  fclose(f);
  if (!found) return false;
  if (!deviceNodeExists(bestC, bestD, 'p')) return false;
  *card = bestC;
  *dev = bestD;
  if (source && srcsz)
    snprintf(source, srcsz, "mme_sql card %d dev %d", bestC, bestD);
  return true;
}

struct NodeCandidate {
  int card;
  int dev;
  bool valid;
};

}  // namespace

int oe_audio_discover_playback(OeAudioDevice *out, char *why, size_t whysz) {
  if (!out) return -1;
  memset(out, 0, sizeof(*out));
  out->card = -1;
  out->dev = -1;
  if (parseMmeDefaultOutput(&out->card, &out->dev, out->source,
                            sizeof(out->source)))
    return 0;

  NodeCandidate best{1, 1, false};
  DIR *d = opendir("/dev/snd");
  if (d) {
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
      int c = -1, dv = -1;
      if (!parsePcmNode(de->d_name, 'p', &c, &dv)) continue;
      /* Prefer a software-mix playback node (dev 1) on the lowest card; a
       * hardware playback node (dev 0) is the secondary fallback. */
      int score = (dv == 1 ? 1000 : (dv == 0 ? 500 : 0)) - c * 10 - dv;
      int bestScore = best.valid
                          ? ((best.dev == 1 ? 1000 : (best.dev == 0 ? 500 : 0)) -
                             best.card * 10 - best.dev)
                          : -100000;
      if (score > bestScore) {
        best.card = c;
        best.dev = dv;
        best.valid = true;
      }
    }
    closedir(d);
  }
  if (best.valid) {
    out->card = best.card;
    out->dev = best.dev;
    snprintf(out->source, sizeof(out->source), "enum card %d dev %d",
             out->card, out->dev);
    return 0;
  }
  if (why && whysz) snprintf(why, whysz, "no ALSA playback node found");
  return -1;
}

int oe_audio_discover_capture(OeAudioDevice *out, char *why, size_t whysz) {
  if (!out) return -1;
  memset(out, 0, sizeof(*out));
  out->card = -1;
  out->dev = -1;
  NodeCandidate best{0, 0, false};
  DIR *d = opendir("/dev/snd");
  if (d) {
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
      int c = -1, dv = -1;
      if (!parsePcmNode(de->d_name, 'c', &c, &dv)) continue;
      /* Prefer the lowest card/dev capture node; card 0 dev 0 is the normal
       * microphone path on Entune 2.0, but any discovered node works. */
      int score = -(c * 100 + dv);
      int bestScore = best.valid ? -(best.card * 100 + best.dev) : -100000;
      if (score > bestScore) {
        best.card = c;
        best.dev = dv;
        best.valid = true;
      }
    }
    closedir(d);
  }
  if (best.valid) {
    out->card = best.card;
    out->dev = best.dev;
    snprintf(out->source, sizeof(out->source), "enum card %d dev %d",
             out->card, out->dev);
    return 0;
  }
  if (why && whysz) snprintf(why, whysz, "no ALSA capture node found");
  return -1;
}
