# Flux Broadcaster — Σχέδιο

Κατάσταση: ιδιωτικό branch `private/flux-broadcaster`, μόνο τοπικά (το push είναι μπλοκαρισμένο).
Εφαρμογή: `apps/flux-broadcaster`, έκδοση `apps/flux-broadcaster/VERSION.txt`.

## 1. Στόχος

Εφαρμογή live παραγωγής και streaming που δουλεύει όπως το OBS (σκηνές, πηγές, preview/program, outputs),
με τέσσερις διαφορές:

1. **Ταχύτητα.** Όλη η ροή εικόνας μένει στη GPU: capture → σύνθεση → encoder, χωρίς αντιγραφές στη CPU
   και χωρίς μετατροπές χρωμάτων που δεν χρειάζονται.
2. **Flux Motion ενσωματωμένο.** Οι τίτλοι, τα live cues, οι κάμερες και οι μάσκες του Flux Motion είναι
   πηγές πρώτης κατηγορίας, όχι plugin.
3. **Πολλά outputs ταυτόχρονα.** Όσα streams και recordings χρειάζονται, το καθένα με δική του ανάλυση,
   encoder, bitrate, ήχο και σκηνή (π.χ. οριζόντιο YouTube, κάθετο TikTok, ISO εγγραφές καμερών).
4. **Σύγχρονα GPU APIs.** DX12 ως κύριο backend, Vulkan δεύτερο. Υποστήριξη DLSS/FSR/XeSS,
   NVIDIA Maxine/Broadcast effects, HDR και 10-bit.

Το interface πρέπει να είναι σύγχρονο και εύκολο, και κάθε ρύθμιση να μπορεί να αλλάξει και να αποθηκευτεί.

## 2. Βασικές αποφάσεις

| Απόφαση | Επιλογή | Γιατί |
| --- | --- | --- |
| Βάση | Δική μας μηχανή, όχι fork του OBS | Το libobs είναι χτισμένο γύρω από D3D11/OpenGL και GPL. DX12/Vulkan και μοιρασμένα encodes θέλουν άλλη αρχιτεκτονική. |
| Γλώσσα | C++20 | Όπως το υπόλοιπο Flux Suite, και μοιράζεται κώδικα με το `flux-common`. |
| Render | Δικό μας RHI: DX12 πρώτα, Vulkan μετά | Ένα επίπεδο αφαίρεσης, ώστε η σύνθεση να γράφεται μία φορά. |
| UI | Qt 6 Quick (QML) με backend D3D12 | Ομαλά animations και docks που στήνει ο χρήστης. Το preview σχεδιάζεται στην ίδια συσκευή GPU με τη μηχανή. |
| Encoding | NVENC / AMF / QSV απευθείας, FFmpeg για muxing και software encoders | Τα textures της σύνθεσης περνούν στον encoder χωρίς download. |
| Ρυθμίσεις | JSON προφίλ (σκηνές, outputs, layout, hotkeys) | Εύκολα σε diff, backup και μεταφορά σε άλλο μηχάνημα. |

## 3. Αρχιτεκτονική

```
 Πηγές (threads capture)            Μηχανή σύνθεσης (GPU timeline)              Outputs
 ─────────────────────────          ──────────────────────────────              ──────────────────────
 Οθόνη / παράθυρο (WGC)  ─┐         ┌─ Render graph ανά σκηνή ─┐               ┌─ Encode A (NVENC 1080p60 6 Mbps) ─┬─ Twitch RTMP
 Κάμερες (Media Foundation)├─ GPU ─►│  layers, φίλτρα, LUT,     ├─► Program ─┬─►│                                   └─ Τοπική εγγραφή MKV
 DeckLink / NDI           │  tex   │  transitions, upscale     │  frames    │  ├─ Encode B (NVENC 1080x1920 κάθετο) ─── TikTok
 Media / εικόνες          │         └─ Flux Motion (titles) ────┘            │  └─ ISO εγγραφή κάμερας 1 (ProRes/HEVC)
 Flux Motion τίτλοι      ─┘                                                  └─► Preview (Qt Quick, ίδια συσκευή D3D12)

 Ήχος: ξεχωριστό thread, mixer με buses, κάθε output διαλέγει ποια buses παίρνει.
 Ρολόι: ένα master clock (ήχος ή genlock). Η εικόνα και ο ήχος παίρνουν timestamp από αυτό.
```

### 3.1 Μηχανή (`src/engine`)

- **GPU device:** ένα `ID3D12Device` για όλη την εφαρμογή, με ξεχωριστές ουρές για graphics, compute και copy.
  Το Qt Quick χρησιμοποιεί την ίδια συσκευή μέσω `QQuickGraphicsDevice::fromAdapter` / `fromDeviceAndContext`,
  ώστε το preview να διαβάζει απευθείας το texture της σύνθεσης.
- **Render graph:** κάθε σκηνή γίνεται graph από passes. Ο graph βγάζει μόνος του barriers, ξαναχρησιμοποιεί
  textures και παραλείπει όσα δεν φαίνονται. Μια σκηνή που εμφανίζεται σε πολλά outputs αποδίδεται μία φορά.
- **Frame pacing:** ένα triple-buffered ring από program frames με fences, χωρίς blocking του UI thread.
- **Χρώμα:** εσωτερικά linear FP16, έξοδος Rec.709 ή Rec.2100 PQ/HLG. Συνεπής μετατροπή NV12/P010 σε compute.
- **Upscaling:** μέσω NVIDIA Streamline (DLSS SR, Frame Generation όπου έχει νόημα), FSR 3 και XeSS με fallback.
  Χρήσεις: βαριές πηγές (3D τίτλοι, παιχνίδια) αποδίδονται σε μικρότερη ανάλυση. Κάμερες 1080p βγαίνουν σε 4K.
- **Effects:** NVIDIA Maxine (αφαίρεση φόντου, eye contact, noise removal), με εναλλακτική σε ONNX Runtime DirectML.

### 3.2 Πηγές (`src/sources`)

| Πηγή | API |
| --- | --- |
| Οθόνη / παράθυρο | Windows Graphics Capture (zero-copy D3D11 → D3D12 shared handle) |
| Παιχνίδι | WGC, και αργότερα hook D3D11/12/Vulkan |
| Κάμερα / κάρτα capture | Media Foundation, DeckLink SDK |
| Δίκτυο | NDI 6, SRT input, WHIP input |
| Media | FFmpeg με hardware decode (D3D12 Video / NVDEC) |
| Flux Motion | Το `flux-common` renderer μέσω των `editor_host` interfaces |
| Browser | CEF με shared textures (φάση 3) |

### 3.3 Flux Motion

Το Flux Broadcaster γίνεται ένας ακόμη **host**, όπως το OBS plugin (`plugins/obs/flux-motion`):

- Υλοποιεί τα `editor_host::*` interfaces (`packages/flux-common/Shared/editor-host-interfaces.h`):
  λίστα πηγών τίτλων, program commands, live cues (`LiveCueEvent`), αλλαγές σκηνής.
- Ο renderer του Flux Motion γράφει απευθείας σε texture της μηχανής, με την ίδια GPU συσκευή.
- Ο editor του Flux Motion ανοίγει από μέσα, και ο κατάλογος τίτλων/cues γίνεται dock.
- Το live log (Cuer) έρχεται χωρίς plugin: κάθε cue και αλλαγή σκηνής γράφεται στο log της εγγραφής.

**Υλοποίηση (φάση 4, Development Version 10):** ο compositor του Flux Motion είναι χτισμένος πάνω στα γραφικά
του libobs (D3D11), οπότε δεν μπαίνει απευθείας στη D3D12 μηχανή. Τρέχει σε βοηθητική διεργασία,
`flux-motion-renderer --broadcaster-title-server`, με το ίδιο title source, την ίδια λογική cue και τον ίδιο
GPU compositor με το OBS plugin, στην ίδια GPU (επιλογή adapter με LUID). Κάθε τίτλος γράφει σε τρία D3D11
textures κοινόχρηστα με τη μηχανή (NT handles) και σηματοδοτεί κοινό fence με τον αύξοντα αριθμό του frame.
Η μηχανή δείχνει το νεότερο ολοκληρωμένο frame και σηματοδοτεί δικό της fence μετά το frame της, ώστε ο
server να μην ξαναγράφει texture που διαβάζεται. Δεν περνάει κανένα pixel από τη CPU. Εντολές και κατάσταση
περνούν από stdin/stdout. Η διεργασία ανήκει σε job object και κλείνει μαζί με την εφαρμογή. Αν κολλήσει,
χάνονται μόνο οι τίτλοι και όχι το program ή το stream. Οι τίτλοι είναι από το store του editor του Flux
Motion. Το «Edit in Flux Motion» ανοίγει τον editor με `--title-id`. Τα cue και οι αλλαγές σκηνής γράφονται
στο `logs/live-<ημερομηνία>.log`.

**Μέτρηση (Development Version 10):** σε 16 εντολές (cue και uncue, 60 fps), οι 13 βγήκαν στο program στο
αμέσως επόμενο frame (8–13,5 ms μετά την εντολή) και οι 3 στο δεύτερο (19–22 ms). Η εγγραφή είχε 4.311
frames χωρίς κενά, η μηχανή έμεινε στα 0,03 ms GPU ανά frame, και το D3D12 debug layer δεν έβγαλε μηνύματα.
Το δεύτερο frame προέκυπτε όταν η εντολή έφτανε λίγο πριν το tick: ο server αποδίδει με το δικό του ρολόι
(libobs video thread), που δεν ήταν σε φάση με τη μηχανή.

**Ευθυγράμμιση φάσης (Development Version 11, Flux Motion 591):** η μηχανή δίνει στον server το πλέγμα των
ticks της (`--tick-origin-ns`, και την εντολή `grid` όταν αλλάζουν τα fps). Ο server βάζει το video clock
του libobs 0,5 ms μετά από κάθε tick: το `obs_reset_video` ξεκινά νέο video thread, αλλά πρώτα περιμένει το
επόμενο frame του παλιού. Γι' αυτό ο server τρέχει πρώτα στιγμιαία στα 1000 fps, κάνει reset ακριβώς τη
σωστή στιγμή, μετρά το σφάλμα με `obs_get_video_frame_time()` και διορθώνει. Συνήθως χρειάζονται 2–5
προσπάθειες, με τελικό σφάλμα κάτω από 0,25 ms. Κάθε 10 s ελέγχει την ολίσθηση και ξαναευθυγραμμίζει όταν
δεν είναι τίτλος στον αέρα. Η τιμή του fence κάθε frame είναι 4 × (tick της μηχανής σε µs του QPC) + texture.
Έτσι η μηχανή στο tick της περιμένει (έως 8 ms) ακριβώς το frame εκείνου του tick, και οι τιμές μένουν
αύξουσες και όταν αλλάζουν τα fps.
**Μέτρηση:** και οι 32 εντολές (σε 2 λεπτά, με τυχαία φάση ως προς τα ticks) βγήκαν στο επόμενο frame,
0,9–15,1 ms μετά την εντολή (60 fps, ένα frame = 16,7 ms). Η εγγραφή είχε 7.310 frames σε 121,8 s χωρίς
κενά. Η μηχανή δεν έχασε tick και το D3D12 debug layer δεν έβγαλε μηνύματα.

**Κλείσιμο φάσης 4 (Development Version 12, Flux Motion 592):**
- **Ήχος τίτλων.** Ο server παίρνει τον ήχο κάθε τίτλου από το libobs (audio capture callback, 48 kHz
  stereo) και τον γράφει σε ring buffer σε κοινόχρηστη μνήμη (`broadcaster-title-audio.h`), με το QPC
  timestamp κάθε κομματιού. Η μηχανή τον διαβάζει ως κανάλι «Flux Motion titles» του mixer, που προστίθεται
  μόνο του με τον πρώτο τίτλο. Ακούγεται μόνο ο τίτλος που είναι σε ορατό layer της σκηνής program (ή της
  σκηνής που φεύγει σε μετάβαση). **Μέτρηση:** τίτλος με μπιπ στο 0 s του timeline: το μπιπ και το πρώτο
  pixel του τίτλου στην εγγραφή απέχουν 1 ms (0,866 και 0,867 s). Με τον τίτλο μόνο στο preview, η εγγραφή
  βγήκε σιωπηλή.
- **Ενημέρωση όταν ο editor αποθηκεύει.** Ο server ελέγχει κάθε 500 ms τα attributes του store (χρόνος
  εγγραφής και μέγεθος, χωρίς να ανοίγει το αρχείο), και το ξαναφορτώνει όταν σταθεροποιηθεί. Η λίστα
  τίτλων ανανεώνεται. Ένας τίτλος στον αέρα κρατά ό,τι δείχνει, και οι αλλαγές βγαίνουν στο επόμενο cue,
  όπως στο Flux Motion. Αν αλλάξει το μέγεθος του τίτλου, ξανασυνδέεται μόνος του (~5 ms). Το
  `QFileSystemWatcher` και η ανάγνωση του store χωρίς `FILE_SHARE_DELETE` έκαναν τις ατομικές αποθηκεύσεις
  του editor να αποτυγχάνουν (6 στις 80). Με τον έλεγχο attributes και ανάγνωση με share-delete (στον
  κοινό πυρήνα του Flux Motion): 0 στις 150.
- **Cue rows στο dock.** Η λίστα τίτλων φέρνει τις γραμμές cue κάθε τίτλου (έως 1000, με τις εκτεθειμένες
  τιμές ενωμένες). Το dock τις δείχνει κάτω από τον τίτλο, με κουμπί cue ανά γραμμή, και επισημαίνει τη
  γραμμή στον αέρα. Τίτλοι με γραμμές παίρνουν cue και uncue μέσα από το store, όπως το dock και τα hotkeys
  του Flux Motion, οπότε κρατούν τη συμπεριφορά του (σε Loop/Pause, άλλη γραμμή στον αέρα παίζει πρώτα το
  outro της). Οι εντολές περνούν από το κύριο νήμα του server. **Μέτρηση:** οι γραμμές 2, 3 και 1 βγήκαν
  με το σωστό κείμενο, και η αλλαγή γραμμής ενώ ήταν άλλη στον αέρα έπαιξε outro και μετά τη νέα γραμμή.
  Τα cue βγήκαν στο program 0,1–10,7 ms μετά την εντολή, δηλαδή πάντα στο επόμενο frame.

### 3.4 Outputs (`src/engine/media`)

- Ένα **output** είναι: πηγή (program, σκηνή ή μεμονωμένη πηγή για ISO), canvas (ανάλυση, fps, προσανατολισμός),
  ρυθμίσεις encoder, audio buses, προορισμός.
- Τα outputs με ίδιο canvas και ίδιες ρυθμίσεις encoder **μοιράζονται το ίδιο encode**. Ένα RTMP stream και
  μια εγγραφή με ίδιες ρυθμίσεις κοστίζουν ένα encode.
- Πρωτόκολλα: RTMP/RTMPS, SRT, WHIP (WebRTC), HLS, και Enhanced RTMP για HEVC/AV1.
- Εγγραφή: MKV/MP4 (fragmented, ώστε να σώζεται σε crash), ISO ανά κάμερα, replay buffer.
- Κάθε output ξεκινά/σταματά ανεξάρτητα, με αυτόματη επανασύνδεση και ένδειξη υγείας (bitrate, dropped frames, RTT).

### 3.5 Interface (`qml/`)

- **Layout:** σκηνές αριστερά, preview/program στο κέντρο (studio mode με ένα κλικ), πηγές και ιδιότητες δεξιά,
  ήχος και outputs κάτω. Όλα είναι docks που μετακινούνται, κρύβονται και αποθηκεύονται σε προφίλ layout.
- **Γραμμή outputs:** κάθε stream/εγγραφή έχει δική της κάρτα με κατάσταση, χρόνο, bitrate και κουμπί.
  Το "Go Live" ξεκινά όσα outputs είναι επιλεγμένα.
- **Command palette** (Ctrl+K) για κάθε ενέργεια, και hotkeys για όλα.
- **Θέμα:** οι ουδέτεροι τόνοι του Flux Suite (`flux-theme-tokens.h`) με δικό του πορτοκαλί accent
  (`kBroadcasterAccent`), όπως και το εικονίδιο της εφαρμογής.
- **Εικονίδια:** μόνο Tabler.
- **Ελληνικά και αγγλικά** από την αρχή.
- **Development Version** στη γραμμή τίτλου.

### 3.6 Ήχος

Mixer σε δικό του thread με 32-bit float. Ανά κανάλι: gain, mute, monitor, φίλτρα (gate, compressor, EQ,
noise suppression). Buses με routing ανά output. Loudness meter (LUFS) για κάθε output.
Υποστήριξη WASAPI, ASIO (προαιρετικά) και ήχου ανά εφαρμογή (process loopback).

### 3.7 Παραμετροποίηση και επεκτάσεις

- Κάθε ρύθμιση σε JSON προφίλ, με import/export.
- Τοπικό API (WebSocket, συμβατό σε λογική με obs-websocket) για Stream Deck, Companion και scripts.
- Δικό μας plugin SDK (C ABI) σε επόμενη φάση. Συμβατότητα με OBS plugins **δεν** είναι στόχος.

## 4. Φάσεις

| Φάση | Περιεχόμενο | Κριτήριο ολοκλήρωσης |
| --- | --- | --- |
| **0. Σκελετός** ✅ | CMake target, παράθυρο QML σε D3D12, preview με test pattern στην GPU, πληροφορίες GPU, mock layout | Χτίζεται και ανοίγει. Η γραμμή κατάστασης δείχνει backend και GPU. |
| **1. Μηχανή** ✅ | Δικό μας D3D12 device κοινό με το Qt, render graph, σκηνές με layers, capture οθόνης και κάμερας | 1080p60 program με 2 πηγές, < 1 ms GPU ανά frame. |
| **2. Ένα output** ✅ | NVENC από texture, RTMP + εγγραφή MKV, mixer ήχου, sync | Stream 1 ώρας χωρίς dropped frames ή απόκλιση ήχου. **Αποτέλεσμα:** 215.992/215.992 frames, 0 κενά σε εικόνα και ήχο, A/V σταθερό στα 3,8 ms από την αρχή ως το τέλος. |
| **3. Πολλά outputs** ✅ | Μοιρασμένα encodes, πολλαπλά canvases (κάθετο), ISO, SRT/WHIP | 3 outputs ταυτόχρονα με 2 encodes. **Αποτέλεσμα:** 5 outputs (RTMP, MKV, SRT κάθετο, replay, ISO 720p) σε 3 encodes για 40 s, 0 κενά, A/V 4 ms παντού. HLS 60 s: 30 segments, 3.591 frames χωρίς κενά, AAC χωρίς κενά. **WHIP:** το FFmpeg των obs-deps κάνει DTLS με Schannel, που δεν συνεννοείται με WebRTC servers (ούτε τα builds του BtbN με Schannel ή του gyan με GnuTLS: στο 8.1 μόνο το OpenSSL έχει πλήρες DTLS). Γι' αυτό χτίζουμε δικό μας FFmpeg 8.1.4 (`scripts/build-ffmpeg-openssl.sh`, MinGW-w64 σε WSL) με OpenSSL 3.5.10, Opus 1.6.1, SRT 1.5.7 και zlib στατικά μέσα στα DLL, και ένα patch ώστε το SDP να δηλώνει στερεοφωνικό Opus (`stereo=1;sprop-stereo=1`, RFC 7587· χωρίς αυτό ο παραλήπτης το αποκωδικοποιεί μονοφωνικό). Ο Broadcaster το χρησιμοποιεί με `FLUX_BROADCASTER_FFMPEG`. Τα network outputs έχουν πλέον 2 s για να κλείσουν σωστά, ώστε το WHIP να στέλνει το DELETE. **Μέτρηση** (MediaMTX 1.22.1, localhost, 60 s): 3.588 frames σε 59,8 s, 0 κενά σε εικόνα και ήχο, Opus στερεοφωνικό, DTLS σε ~1 s, η σύνοδος κλείνει αμέσως. Με το ίδιο FFmpeg, MKV, MP4, HLS και SRT ταυτόχρονα (20 s) χωρίς κενά. |
| **4. Flux Motion** ✅ | Host interfaces, τίτλοι ως πηγές, dock cues, editor μέσα από την εφαρμογή | Live cue από το dock βγαίνει στο program στο επόμενο frame. **Αποτέλεσμα:** 32/32 εντολές στο επόμενο frame, με ήχο τίτλων, ενημέρωση από τον editor και cue rows (§3.3). |
| **5. GPU features** (σε εξέλιξη, §4.2) | DLSS/FSR/XeSS, Maxine effects, HDR, Vulkan backend | Ίδια σκηνή σε DX12 και Vulkan με ίδιο αποτέλεσμα. |
| **6. Ολοκλήρωση** (σε εξέλιξη, §4.3) | Docks, command palette, WebSocket API, plugin SDK, installer στο Flux Suite | Έτοιμο για alpha. |

### 4.1 Εκκρεμότητες από τις φάσεις 0–4 (στην άκρη)

Τα κριτήρια των φάσεων 0–4 καλύφθηκαν, αλλά τα παρακάτω του §3 δεν έχουν γίνει. Αποφασίστηκε (Development
Version 13) να περιμένουν, και να προχωρήσει πρώτα η φάση 5:

- **Πηγές (§3.2):** NDI, DeckLink, SRT/WHIP input, αρχεία media με hardware decode, browser (CEF).
- **Ήχος (§3.6):** φίλτρα (gate, compressor, EQ, noise suppression), monitor, LUFS ανά output, ASIO,
  ήχος ανά εφαρμογή (process loopback).
- **Outputs (§3.4):** δοκιμή Enhanced RTMP (HEVC/AV1) προς πραγματική πλατφόρμα.

### 4.2 Φάση 5 αναλυτικά

**Διόρθωση στόχου.** Το DLSS SR, το XeSS και το FSR 2/3 είναι temporal upscalers: θέλουν motion vectors και
depth από τον renderer που έφτιαξε την εικόνα. Κάμερες, capture και βίντεο δεν τα έχουν, οπότε εκεί δεν
εφαρμόζονται. Για τις πηγές μας τα σωστά εργαλεία είναι το NVIDIA RTX Video Super Resolution (μέσω Maxine)
και το FSR 1 (spatial, ανοιχτό, σε κάθε GPU).

| Βήμα | Περιεχόμενο | Κριτήριο |
| --- | --- | --- |
| **5α Χρώμα και HDR** | Σύνθεση σε linear FP16. Κάθε output διαλέγει SDR Rec.709 8-bit, SDR 10-bit, HDR PQ ή HDR HLG (Rec.2100, P010, HEVC/AV1 Main10). HDR capture οθόνης (WGC σε FP16). | Το SDR βγαίνει ίδιο με πριν (±1 code value). Λευκό SDR σε output PQ = 203 nits. Ο muxer γράφει BT.2020/PQ ή HLG. |
| **5β Upscaling** | FSR 1 (EASU + RCAS) ανά layer ή output, RTX VSR όπου υπάρχει | 1080p κάμερα σε 4K output, με κόστος GPU μετρημένο. |
| **5γ Maxine** | Αφαίρεση φόντου, denoise και super resolution (VFX SDK), noise removal ήχου, eye contact. Interop D3D12 ↔ CUDA. | Αφαίρεση φόντου σε κάμερα 1080p60 χωρίς χαμένα frames. |
| **5δ Vulkan** | Επίπεδο RHI και backend Vulkan. Στα Windows τα WGC, NVENC και Qt είναι D3D: το Vulkan αφορά κυρίως το Linux. | Ίδια σκηνή σε DX12 και Vulkan με ίδιο αποτέλεσμα. |

Στο μηχάνημα ανάπτυξης (RTX 5070 Ti) δεν υπάρχει ακόμη κανένα από τα SDK των 5β–5δ (Vulkan SDK, CUDA,
Maxine). Το 5α δεν χρειάζεται SDK, και όλα τα επόμενα γράφουν πάνω στη μορφή του, γι' αυτό πάει πρώτο.

**5α, πρώτο μέρος (Development Version 14).** Οι σκηνές συντίθενται σε linear FP16 (Rec.709 primaries,
1.0 = λευκό SDR). Οι πηγές SDR αποκωδικοποιούνται από sRGB μετά το filtering, και κάθε output κωδικοποιεί με
το ακριβές αντίστροφο, οπότε SDR μέσα δίνει SDR έξω χωρίς αλλαγή. Κάθε output διαλέγει χρώμα: SDR 8-bit
(NV12), SDR 10-bit, HDR10 (PQ) ή HLG (P010, HEVC Main10 ή AV1, VUI και tags του muxer BT.2020 με PQ ή
HLG). Το λευκό SDR βγαίνει στα 203 nits (BT.2408). Στο HLG αυτό είναι το 75% του σήματος, με ονομαστική
κορυφή 1000 nits. Το chroma υπολογίζεται από τα τέσσερα pixels του κάθε 2×2 αφού κωδικοποιηθούν, οπότε μια
επίπεδη περιοχή δίνει ακριβώς τους κωδικούς του χρώματός της. Τα monitors είναι 8-bit sRGB, με δικό τους
pass. Πάνω από το λευκό το χρώμα κλιμακώνεται ώστε να χωρέσει (κρατά την απόχρωση): δεν γίνεται ακόμη tone
mapping. Η ανάμειξη layers και οι μεταβάσεις γίνονται πλέον σε linear light, όπως στο OBS 28 και μετά: ένα
μισοδιάφανο layer ή ένα crossfade φαίνεται λίγο διαφορετικό από πριν.
**Μέτρηση** (στατική εικόνα ελέγχου, HEVC σχεδόν χωρίς απώλειες, D3D12 debug layer χωρίς μηνύματα):
- SDR ίδιο με το Development Version 13: μέγιστη διαφορά 1 code value σε Y, Cb και Cr, και κανένα pixel πάνω
  από 1.
- PQ: λευκό SDR στο Y' 0,5811 = 203,7 nits (θεωρητικά 0,5806, ίδιος 10-bit κωδικός), γκρι 128 στα 43,9 nits
  (θεωρητικά 43,8). HLG: λευκό στο 0,7500 = 203 nits. Η ράμπα 8-bit σε PQ έχει 5 ζεύγη βημάτων με ίδιο κωδικό,
  όλα κοντά στο λευκό: εκεί ένα βήμα sRGB είναι λιγότερο από έναν κωδικό PQ 10-bit.
- Τα monitors δείχνουν ακριβώς τις τιμές της εικόνας (π.χ. κόκκινο 235, 64, 52).
- Τέσσερα outputs μαζί (H.264 SDR, HEVC SDR 10-bit, PQ, HLG) για 20 s: 0 καθυστερημένα frames, GPU 0,129 ms
  ανά frame (μέγιστο 0,165). Με το ίδιο σενάριο, το Development Version 13 ήταν στα 0,049 ms. Η διαφορά είναι
  ο canvas σε FP16, η αποκωδικοποίηση sRGB και το pass του monitor.
- **Βρέθηκε:** το AV1 δεν ξεκινά, ούτε σε SDR ούτε στο Development Version 13. Το NVENC απορρίπτει το lock
  του bitstream (invalid parameter) με είσοδο D3D12, ενώ το AV1 μέσω CUDA (FFmpeg) δουλεύει στην ίδια κάρτα.
  Δεν το έλυσαν ούτε η απενεργοποίηση B-frame refs και two-pass ούτε ένας μεγαλύτερος buffer. Μέχρι να
  βρεθεί, το HDR βγαίνει με HEVC.

**5α, δεύτερο μέρος: HDR capture.** Όταν η οθόνη (ή η οθόνη του παραθύρου) είναι σε HDR, το WGC παίρνει
FP16 scRGB (1.0 = 80 nits). Η εικόνα κλιμακώνεται κατά 80 / λευκό SDR της επιφάνειας εργασίας (η ρύθμιση
«SDR content brightness» των Windows, από το DisplayConfig). Έτσι το λευκό των Windows γίνεται το λευκό SDR
του canvas και μόνο τα highlights ξεπερνούν το 1.0. Κάθε 2 s ελέγχεται ξανά η οθόνη: αλλαγή HDR ξεκινά ξανά
τον capture στην άλλη μορφή, και αλλαγή του λευκού SDR ισχύει αμέσως. Η ρύθμιση πηγής `captureFormat`
(auto, sdr, fp16· χωρίς UI) εξαναγκάζει μορφή, για δοκιμές.
**Μέτρηση** (FP16 εξαναγκασμένο σε οθόνη SDR, όπου η κλίμακα είναι 1, δίπλα σε 8-bit capture της ίδιας
οθόνης): σε κλίμακα 1:1 το προσημασμένο σφάλμα είναι 0,001 κωδικοί και μηδενικό σε κάθε επίπεδο
φωτεινότητας. Οι επίπεδες περιοχές είναι ίδιες, και οι διαφορές (έως 6 κωδικοί) είναι θόρυβος του encoder σε
περιοχές με υφή. Με σμίκρυνση 4K → 1080 το FP16 φιλτράρει σε linear light και τα 8-bit σε sRGB: οι ακμές
βγαίνουν έως +1,8 κωδικούς φωτεινότερες στους μεσαίους τόνους, που είναι το σωστό αποτέλεσμα.
**Tone mapping.** Γίνεται μόνο στις πηγές HDR, ποτέ στις SDR, οπότε το SDR μένει ακριβώς ίδιο. Τα monitors
και τα outputs SDR παίρνουν canvas όπου οι πηγές HDR περνούν από το EETF του BT.2390 (στο πεδίο PQ, στο
μεγαλύτερο κανάλι ώστε να κρατιέται η απόχρωση), από την κορυφή της οθόνης (DXGI `MaxLuminance`) στο λευκό
SDR. Τα outputs HDR παίρνουν canvas χωρίς tone mapping. Ένα feed συντίθεται μία φορά για κάθε είδος που
χρειάζεται, οπότε ο δεύτερος canvas κοστίζει μόνο όταν υπάρχουν και outputs HDR.
**Μέτρηση σε οθόνη HDR (Development Version 14).** Η DISPLAY1 σε HDR, με λευκό SDR στα 280 nits και κορυφή
351 nits κατά το EDID. Ένα δοκιμαστικό παράθυρο με swap chain scRGB έδειχνε επίπεδα patches από 40 έως 2000
nits, και πάρθηκε με window capture σε PQ (HEVC) και SDR (H.264) ταυτόχρονα:
- PQ: κάθε patch στο 203/280 της φωτεινότητας της οθόνης (280 → 203,7 nits, 1000 → 725,5, 2000 → 1448).
- SDR: 40, 80 και 160 nits στο 0,144, 0,285 και 0,572 του λευκού (θεωρητικά 0,143, 0,286 και 0,571). Το λευκό
  της επιφάνειας εργασίας στο 0,969, και από 400 nits και πάνω (πάνω από την κορυφή της οθόνης) λευκό.
- 0 καθυστερημένα frames, GPU 0,051 ms ανά frame, D3D12 debug layer χωρίς μηνύματα. Το SDR της εικόνας ελέγχου
  έμεινε ίδιο με το Development Version 13 (±1).
- **Βρέθηκε και διορθώθηκε:** το H.264 στο preset P7 δεν ξεκινούσε («need more input»), επειδή το preset
  ανοίγει lookahead και ο encoder κρατά frames. Το lookahead είναι πλέον πάντα κλειστό. Το AV1 δεν
  διορθώθηκε από αυτό.

**Το 5α είναι κλειστό.** Τα 5β–5δ (upscaling, Maxine, Vulkan) περιμένουν τα SDK τους. Αποφασίστηκε να
προχωρήσει πρώτα η φάση 6.

### 4.3 Φάση 6 αναλυτικά

**Ταυτότητα (έγινε).** Το εικονίδιο είναι το ίδιο με των άλλων εφαρμογών του Flux Suite (τρεις μπάρες), σε
πορτοκαλί `#ffa94d → #ef7d1c`, από το `generate_brand_icons.py` όπως όλα. Μπαίνει στο exe (`.rc` με
πληροφορίες έκδοσης), στο παράθυρο και στην κεφαλίδα. Το accent του προεπιλεγμένου θέματος είναι πορτοκαλί
(`kBroadcasterAccent` στο `flux-theme-tokens.h`, `Theme.qml`).

**Dock τίτλων (έγινε).** Ακολουθεί το dock του Flux Motion στο OBS:
- Πάνω, οι πηγές τίτλων με μικρογραφία 64×36 (το screenshot που κρατά ο τίτλος) και αναζήτηση. Το περίγραμμα
  της μικρογραφίας δείχνει την κατάσταση cue με τα χρώματα του OBS dock: κόκκινο στον αέρα, πράσινο σε
  αναμονή, κίτρινο όσο παίζει το outro, με τον χρόνο που απομένει.
- Κάτω, το «Live text» του επιλεγμένου τίτλου: μια γραμμή ανά cue, μια στήλη ανά εκτεθειμένη τιμή με τις
  κεφαλίδες του OBS dock, κουμπί cue ανά γραμμή, διπλό κλικ για take, προηγούμενη και επόμενη γραμμή.
  Ένας τίτλος χωρίς cue rows δείχνει μία γραμμή με το όνομά του, όπως στο OBS.
- Μια γραμμή εργαλείων κάτω από κάθε ενότητα (επεξεργασία στο Flux Motion, ανανέωση, cue, uncue, take).
- Όταν το dock είναι ψηλό, οι δύο ενότητες μπαίνουν η μία κάτω από την άλλη, όπως στο OBS. Στην κάτω σειρά
  του Broadcaster, που είναι φαρδιά και χαμηλή, μπαίνουν δίπλα-δίπλα. Το όριο ανάμεσα στις οθόνες και την
  κάτω σειρά σύρεται.
- Ο title server στέλνει πλέον, συμβατά προς τα πίσω, γραμμή `columns` με τις κεφαλίδες, τα κελιά κάθε
  γραμμής μετά την ενωμένη ετικέτα, και γραμμή `thumb` με τη μικρογραφία (PNG έως 192×108 σε base64). Ένας
  παλιός server δίνει μόνο τις ενωμένες γραμμές, και το dock τις δείχνει σε μία στήλη.

**Command palette και hotkeys (έγινε).** Ctrl+K, ή το πεδίο «Commands» στην κεφαλίδα, ανοίγει λίστα με κάθε
ενέργεια: go live, εγγραφή, replay, studio mode, fade και cut, κάθε σκηνή, πηγές και ήχος, canvases, start/stop
και ρυθμίσεις κάθε output, νέα outputs, cue/uncue/edit κάθε τίτλου και κάθε cue row του. Το φίλτρο θέλει
όλες τις λέξεις και αγνοεί τόνους. Τα βελάκια μετακινούν, το Enter εκτελεί, το Esc κλείνει. Δίπλα σε κάθε
εντολή φαίνεται το hotkey της:

| Hotkey | Ενέργεια |
| --- | --- |
| Ctrl+K | Command palette |
| Ctrl+1 … Ctrl+9 | Σκηνή 1–9 (στο preview σε studio mode) |
| Space / Enter | Fade / cut (studio mode) |
| Ctrl+Shift+M | Studio mode |
| Ctrl+Shift+L | Go live / τέλος |
| Ctrl+Shift+R | Εγγραφή |
| Ctrl+Shift+B | Αποθήκευση replay buffers |
| Ctrl+N / Ctrl+Shift+N | Νέα πηγή / νέα σκηνή |

**Docks, tabs και προφίλ layout (έγινε).** Κάθε dock (σκηνές, πηγές, ιδιότητες, απόδοση, μίκτης, τίτλοι,
outputs) έχει γραμμή τίτλου για σύρσιμο και μενού (⋮). Γύρω από τα monitors υπάρχουν τρεις περιοχές
(αριστερά, δεξιά, κάτω)· ένα dock πέφτει ανάμεσα σε άλλα (δείχνει γραμμή εισαγωγής) ή στη μέση ενός άλλου
και γίνονται tabs. Κάθε ομάδα tabs έχει θέση (πάνω, κάτω, αριστερά, δεξιά) και μορφή (κείμενο, εικονίδιο,
και τα δύο), από δεξί κλικ σε ένα tab. Το μενού του dock το μετακινεί σε άλλη περιοχή ή μέσα στην περιοχή,
το κάνει tab με άλλο, το αποσπά από τα tabs ή το κρύβει. Το κουμπί Layout δείχνει/κρύβει docks, αποθηκεύει
το layout ως όνομα, εφαρμόζει ή σβήνει προφίλ, επαναφέρει το αρχικό και ανοίγει τα hotkeys: πεδίο ανά
εντολή που πιάνει τα πλήκτρα, με σήμανση συγκρούσεων και επαναφορά. Το layout (περιοχές, ομάδες, μεγέθη),
τα προφίλ και οι αλλαγές στα hotkeys γράφονται στο `layouts.json` δίπλα στη συλλογή
(`FLUX_BROADCASTER_LAYOUTS` για άλλη διαδρομή), με ατομική εγγραφή.

**Μικρογραφίες σκηνών (έγινε).** Το dock σκηνών έχει τρεις προβολές (λίστα, λίστα με μικρογραφίες, πλέγμα)
και μέγεθος, που κρατιούνται στο `layouts.json` (`views.scenes`). Όσο φαίνονται μικρογραφίες, ο engine συνθέτει
κάθε τέταρτο frame μία σκηνή του canvas που βλέπουμε, με τη σειρά, έως 320 px στη μεγάλη πλευρά (HDR με tone
mapping όπως τα monitors), τη μετατρέπει σε 8-bit sRGB και την αντιγράφει σε readback buffer (τρία slots, με
το fence του frame). Το interface τη διαβάζει από image provider (`image://scenes/<id>?<serial>`). Όταν το dock
κρύβεται ή η προβολή είναι απλή λίστα, ο engine σταματά.

**Επόμενα:** WebSocket API, plugin SDK, και ο Broadcaster στο installer του Flux Suite.

## 5. Ανοιχτά ερωτήματα

1. Κοινό D3D12 device με το Qt, ή ξεχωριστό device με shared handles; Το κοινό είναι πιο γρήγορο. Το ξεχωριστό
   είναι πιο ανθεκτικό, γιατί ένα crash του UI δεν ρίχνει το stream. Πρόταση: κοινό στη φάση 1, και μέτρηση.
   **Αποτέλεσμα φάσης 1:** το Qt 6.8 μοιράζεται το device αλλά φτιάχνει δική του command queue. Ο συγχρονισμός
   γίνεται με fences στην GPU (το Qt περιμένει το frame fence της μηχανής και σηματοδοτεί ένα interface fence
   πριν ξαναγραφτεί το slot). Μέτρηση: μηχανή 0.03–0.07 ms GPU ανά frame, interface 0.12 ms.
2. Linux: Vulkan και PipeWire capture, ή μόνο Windows στην αρχή; Πρόταση: μόνο Windows μέχρι τη φάση 3.
3. Άδεια χρήσης και licensing των SDK (NVENC, Streamline, NDI, DeckLink) για διανομή μέσα στο Flux Suite.
