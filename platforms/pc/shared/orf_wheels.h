/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The wheels pack (packs/wheels: one INI file per maker, its README the sources): which steering wheel base a device is,
   from DirectInput's product name and its USB vendor and product, and what its maker publishes about it (its peak
   torque, its rotation, its drive) and the particularities of its firmware the port acts on (docs/PORTING_PC.md, "The
   wheels' makers"). Data only: no model is named in the code. Pure C, shared by Open-rFactor.exe (the calibration, the
   card "Force feedback") and rfpc (the log, the firmware's particularities at the effects); each reads the folder its own
   way and hands the files' text here. */

#ifdef __cplusplus
extern "C" {
#endif

#define ORF_WHEELS_DIR "wheels" /* beside rfpc.exe (dist\rfpc\wheels, a copy's rfpc\wheels) */
#define ORF_WHEEL_USB_MAX 8

enum { ORF_DRIVE_UNKNOWN, ORF_DRIVE_GEAR, ORF_DRIVE_BELT, ORF_DRIVE_HYBRID, ORF_DRIVE_DIRECT };
/* The firmware's particularities the port acts on (a trait of the pack's Traits= line) */
enum {
    ORF_TRAIT_SINE_ONLY = 1 /* its firmware plays every periodic effect as a sine (or refuses the other waveforms): the
                               port makes them sines */
};

typedef struct OrfWheelModel {
    char name[80];          /* the model as the pack names it (its section) */
    char maker[32];
    char file[48];          /* the pack's file it comes from */
    unsigned usb[ORF_WHEEL_USB_MAX][2]; /* vendor, product */
    int nusb;
    char words[80];         /* every word in the product name (no case, whole words), "" none */
    char not_words[48];     /* none of these words in it */
    int drive;              /* ORF_DRIVE_* */
    double peak;            /* N m at its full force: its maker's figure, 0 not known */
    double peak_alt;        /* N m: the other figure its maker gives (a stronger power supply, an older firmware, another
                               of its pages), 0 none: the player says which is his */
    double holding;         /* N m: its maker's continuous torque, when it gives one besides the peak (shown only) */
    double rot_max;         /* degrees lock to lock: the most its software offers, -1 no limit, 0 not known */
    double rot_min, rot_default; /* degrees, 0 not known */
    char software[96];      /* its maker's program as Windows lists it among the installed programs: words, '|' between
                               the alternatives; "" none to look for (a program without an installation) */
    unsigned traits;        /* ORF_TRAIT_* */
} OrfWheelModel;

typedef struct OrfWheelTable {
    OrfWheelModel *m;
    int n, cap;
} OrfWheelTable;

/* The models of one file of the pack (its text, its name), added to the table; the number added. */
int orf_wheels_parse(OrfWheelTable *t, const char *text, const char *file);
void orf_wheels_free(OrfWheelTable *t);
/* The model a device is: its USB vendor and product listed by a model whose words (when it has any) are in the name
   (3), its USB identity listed by a model without words (2: a product identity shared by several bases, or a base
   whose name changes with its rim), else a model whose words are all in the name (1); 0 when none. *how the rule
   (0 to 3). */
const OrfWheelModel *orf_wheels_match(const OrfWheelTable *t, const char *name, unsigned vendor, unsigned product, int *how);
/* "gear", "belt", "hybrid (belt and gears)", "direct drive", "" (English: the logs; the launcher translates its own). */
const char *orf_drive_text(int drive);
/* A whole word of name (letters and digits around it end it; no case). */
int orf_has_word(const char *name, const char *word);
/* The model's software found in a list of the installed programs' names ('\n' between them): 1 found, 0 not, -1 none
   to look for. */
int orf_wheel_software_found(const OrfWheelModel *m, const char *installed);
/* A line for the logs: "Cammus DDWB (direct drive, its maker's peak 15 N m, rotation up to 2700 degrees)". */
void orf_wheel_describe(const OrfWheelModel *m, char *out, unsigned cap);

#ifdef __cplusplus
}
#endif
