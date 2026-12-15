# Flux Motion — Καταγραφή εργασιών: Chart, Transitions, Live Cues, Απόδοση

Αρχείο καταγραφής του thread (Development Version 513 → 522). Περιγράφει τους σκοπούς, τι έγινε, τι μένει και πού βρίσκεται ο κώδικας.

## 1. Σκοποί

1. 3D γραφήματα (bar, pie, line, area) με extrusion και bevel, και εξαγωγή label/value/colour κάθε στοιχείου στο dock.
2. Animation εισόδου/εξόδου γραφημάτων (transitions) με presets.
3. Κάθε στοιχείο γραφήματος να αντιστοιχεί σε στήλες στο Live Text Cue.
4. Τύποι μεταβλητών Image / Color / Sound.
5. Σωστό Geometry panel (bevel).
6. Αποδεκτή απόδοση render όταν ένα 3D γράφημα κινείται (στόχος: χαμηλό Render ms στο editor/OBS).

## 2. Τι έχει γίνει

### Dev 513 και πριν
- 3D γραφήματα/πίτες, εξαγωγή label/value/colour ανά τιμή στο dock, intro animations, μεταβλητές Image/Color/Sound.

### Dev 514 — Geometry panel
- Σταθερό ύψος του bevel curve editor (180), κουμπιά προφίλ σε οριζόντιο layout, ανανέωση layout όταν αλλάζει η ορατότητα γραμμών.
- Αρχεία: `src/editor/fxm-bevel-curve-editor.cpp`, `properties-panel/popup-state.inc`, `property-synchronization.inc`.

### Dev 515 — Κατηγορία Transitions → Chart και στήλες cue ανά στοιχείο
- Νέοι τύποι transition: ChartGrow, ChartStagger, ChartFade, ChartBounce, ChartSpin (`layer-transition.h`).
- 12 presets στο `data/effect-transitions/Chart *.fxmtransg` (Grow, Cascade, Fade, Bounce, Spin, με Quick/Slow παραλλαγές), κατηγορία "Transitions/Chart".
- Live Text Cue: μία στήλη ανά στοιχείο, δηλαδή `[row] Category | [row] Value | [row] Color`. Αριθμός row στον πίνακα Data. Κελί χρώματος με swatch και OBS colour picker.
- Αρχεία: `core/live-text-cue-utils.h` (CueSlot, `expand_chart_cue_columns`), `live-cue-state.inc`, `template-library-helpers.inc`, `list-selection-cues.inc`, `live-text-cache-playlist.inc`, `source-runtime.inc`, `title-hotkeys.cpp`, test `live_text_cue_utils_test.cpp`.

### Dev 516 — Διορθώσεις presets
- Το raster path αφαιρούσε τα chart transitions → προστέθηκαν εξαιρέσεις (`layer_transition_type_is_chart`) σε `compatibility-effects-compositor.inc`, `gpu-masks-groups-cache.inc`, `gpu-resources-primitives.inc`.
- Λείπον label "Chart" και αρχεία data/locale στο ProgramData → αντιγράφηκαν.

### Dev 517/518 — Απόδοση, γύρος 1, και επιλογές transition
- Επιλογές "Animate Labels" / "Animate Grid" στα settings των transitions (`chart_animate_labels/grid`, αποθήκευση/φόρτωση, hash cache).
- Cache του outline και του mesh key ανά `local_time`/revision/box (`chart_outline_*` στο `LayerRaster`, `ensure_gpu_extrusion_mesh`).
- Παράλειψη grid/axes/legend/labels στο outline pass.
- Αποτέλεσμα: Render 60 ms → 22 ms, Total 30–40 ms.

### Dev 519 — Απόδοση, γύρος 2 (δεν βελτίωσε)
- `gpu_extrusion_bevel` (`gpu-presentation-readback.inc`): κατά τη διάρκεια chart transition το bevel πέφτει σε 2 segments.
- Μετρήθηκε από τον χρήστη: Render παραμένει 22.6 ms, Total 32.1 ms, 24.3 FPS.
- Πρώτη εγκατάσταση αντέγραψε μόνο το `flux-motion.dll`· ο editor έδειχνε 518. Διορθώθηκε με αντιγραφή και των `Flux Motion.exe`, `flux-motion-renderer.exe`, `VERSION.txt` (plugin folder και `%LOCALAPPDATA%\Flux Suite\Flux Motion`).

### Dev 520 — Προσωρινή καταγραφή απόδοσης (χτισμένο, ΔΕΝ εγκατεστημένο)
- Στο `ensure_gpu_extrusion_mesh` γράφει στο `%TEMP%\fxm-mesh-profile.txt`: prep, walls+index, upload, vertices, indices, segments.
- Προστέθηκαν `#include <QFile>/<QDir>/<QTextStream>` στο `title-source.cpp`.
- **Πρέπει να αφαιρεθεί** πριν από οποιοδήποτε release.

### Dev 521 — Απλοποίηση 3D mesh
- Μέτρηση (εργαλείο έξω από την εφαρμογή, `build_side_walls` + `index_mesh`): ένα τυπικό γράφημα είχε 30.000–45.000 τρίγωνα, ακόμη και χωρίς ορατό bevel. Αιτία: το εσωτερικό κόβεται σε πλέγμα έως 6.000 κελιών και κάθε κελί γίνεται χωριστά τρίγωνα, και στο επίπεδο πρόσωπο. Τα γραφήματα χωρίς bevel παίρνουν αόρατο chamfer 0,02, άρα περνούν κι αυτά από το πλέγμα. Γι' αυτό η μείωση των segments στο Dev 519 δεν βοήθησε.
- `extrusion-mesh.cpp`: γειτονικά κομμάτια με την ίδια επιφάνεια (επίπεδο πρόσωπο ή κλίση της ίδιας ευθείας ακμής) ενώνονται. Bar 5–13× λιγότερα τρίγωνα, area 3–4×, pie 2–3×. Διαφορά επιφάνειας ≤0,001 μονάδες.
- Ο υπολογισμός εντός/εκτός ανά κομμάτι γίνεται πλέον ανά οριζόντια ζώνη αντί για όλα τα προηγούμενα columns (O(n) αντί O(n²)). Το αποτέλεσμα είναι ίδιο: ίδιος αριθμός τριγώνων στο Off.
- Preferences → Advanced → "3D Mesh Simplification": Off / Balanced (default, χωρίς αλλαγή σχήματος) / Strong (αραιότερο πλέγμα στις γωνίες: μέση διαφορά ≤0,0007, τοπικά έως ~0,5 μονάδες). Ισχύει για όλα τα 3D (shapes, text, charts). Μπαίνει στο key του mesh και στα cache keys.
- Default bevel segments: 3 (ήταν 6).
- Αφαιρέθηκε η πτώση σε 2 segments κατά τη διάρκεια chart transition (Dev 519): άλλαζε την εμφάνιση στο τέλος της κίνησης.

### Dev 522 — Προϋπολογισμός chart meshes (επιλογή Α)
- Κατά τη διάρκεια chart transition ή intro, worker threads (μισοί πυρήνες, έως 6) χτίζουν εκ των προτέρων τα επόμενα frames του mesh στον ρυθμό αναπαραγωγής: το βήμα ανάμεσα στους δύο τελευταίους χρόνους, αλλιώς τη διάρκεια frame του OBS. Ορίζοντας 4 s, μόνο μέσα στα παράθυρα κίνησης.
- Το render χρησιμοποιεί ένα έτοιμο frame μόνο όταν ο χρόνος του ταιριάζει μέσα σε 0,1 ms και το βάθος είναι ίδιο. Αλλιώς χτίζει όπως πριν, άρα η εμφάνιση δεν αλλάζει. Τα frames που χτίζονται επί τόπου κρατιούνται για επανάληψη.
- Τα GPU buffers μένουν με το frame (έως 256 MB ανά session), άρα μια επανάληψη δεν κοστίζει CPU. Τα αντίγραφα CPU έχουν όριο 384 MB ανά γράφημα και αποδεσμεύονται μετά από 30 s χωρίς σχεδίαση.
- Ακυρώνονται όταν αλλάζει το layer (content fingerprint) ή το επίπεδο απλοποίησης. Δεν χρησιμοποιούνται όσο τρέχει μετάβαση τιμών live δεδομένων.
- Κώδικας: `ChartMeshPrebuild`/`GpuExtrusionBuffers::borrowed` (`gpu-effects-transitions.inc`), `use_prebuilt_chart_mesh`, `build_chart_solid_mesh` (`gpu-presentation-readback.inc`), σταμάτημα και αποδέσμευση στο `title_gpu_render_session_destroy`.
- Προσωρινή καταγραφή: μία γραμμή ανά δευτερόλεπτο στο `%TEMP%\fxm-mesh-profile.txt` με frames από τα έτοιμα / χτισμένα επί τόπου. **Πρέπει να αφαιρεθεί** πριν από release.

## 3. Ανοιχτό ζήτημα: γιατί το Render είναι ~22 ms

- Υπόθεση (μη επιβεβαιωμένη): το 3D πλέγμα πλευρών/bevel ξαναχτίζεται κάθε frame του transition και ανεβαίνει στη GPU, και για shadow pass και για color pass. Μετρήσεις μεμονωμένα: ~9 ms (bar), ~31 ms (pie), ~86 ms (line) με bevel 6 segments, συν `index_mesh` 3–17 ms. Raster του chart ~1 ms, outline ≤3 ms.
- Αντίφαση: η μείωση σε 2 segments δεν άλλαξε το Render. Είτε το πλέγμα δεν είναι το κυρίαρχο κόστος στη σκηνή του χρήστη, είτε η μείωση δεν εφαρμόζεται στη διαδρομή του editor.
- Μέτρηση με το scratch `preview.exe` δεν δούλεψε (δεν έγραφε νέο `timing.txt`)· τα νούμερα παραπάνω είναι από πριν την αλλαγή.

## 4. Επόμενα βήματα

1. Εγκατάσταση Dev 520 (κλείσιμο OBS/editor, elevated copy των plugin dll, exes, VERSION), εκτέλεση ενός chart transition και ανάγνωση του `%TEMP%\fxm-mesh-profile.txt`.
2. Με βάση τα νούμερα: μείωση κόστους πλέγματος (λιγότερα segments, χωρίς `index_mesh`, quantized χρόνος, χαμηλότερη ανάλυση για line/area, ή κίνηση μέσω transform αντί για rebuild) ή αναζήτηση άλλου κυρίαρχου κόστους (shadow pass, raster, upload).
3. Αφαίρεση της προσωρινής καταγραφής, bump έκδοσης, νέο build και έγκριση του χρήστη πριν από κάθε εγκατάσταση.

## 5. Γνωστά εκκρεμή / εκτός πεδίου

- Δεν υπάρχουν unit tests για την αποθήκευση των τύπων μεταβλητών.
- Οι Sound μεταβλητές δεν έχουν layer που τις καταναλώνει.
- Labels γραφήματος κόβονται σε κατευθύνσεις Center/Forward.
- Προϋπάρχοντα σφάλματα, που δεν αγγίχτηκαν: το target `flux-motion.dll` δεν συνδέεται (WIP `fxm_edit_color_popup` στο `layer-stack-widget.cpp`) και το `live_text_table_mapping_contract_test` αποτυγχάνει (WIP `has_user_override`).

## 6. Σημειώσεις εργασίας

- Εγκατάσταση: κλείνω μόνος μου OBS/editor, κρατώ backup, και αντιγράφω με elevation στο `C:\ProgramData\obs-studio\plugins\flux-motion` (και data) και στο `%LOCALAPPDATA%\Flux Suite\Flux Motion`.
- Οπτικές αλλαγές: δείχνω screenshots και περιμένω έγκριση πριν εφαρμόσω/εγκαταστήσω.
- Κάθε αλλαγή + build αυξάνει το Development Version και εμφανίζεται στον τίτλο του editor.
- Εικονίδια μόνο από Tabler/opensvg.dev, ποτέ παραγόμενα.
