# OpenStage v0.1.0

Primeira release pública do OpenStage, um palco open source para teclado com
motor DSP em C++20, plugin LV2 e aplicativo Android de baixa latência.

## Destaques

- **Motor DSP com ABI C estável (`STAGE_ABI_VERSION 1`)**: `stage_dsp.h` válido
  em C11 e C++20, sem STL/exceções na fronteira; blocos pré-alocados e caminho
  de áudio livre de alocação, mutex e I/O. Filas lock-free para parâmetros e
  MIDI, smoother de parâmetros e resposta a Panic (CC123/CC120).
- **Três slots de instrumento**:
  - Piano SFZ via libsfizz 1.2.3, com `stage_load_sfz()` executado apenas em
    thread de trabalho e hot-swap lock-free com instâncias antigas aposentadas
    fora do callback de áudio;
  - Órgão tonewheel baseado em setBfree (DSP embutido em
    `third_party/setBfree`), com 9 drawbars, percussão e Leslie
    slow/fast/stop;
  - Sintetizador subtrativo PolyBLEP integrado.
- **Rack de efeitos em tempo real**: EQ de 3 bandas, drive, modulação
  (chorus/tremolo/phaser), delay e reverb, com bypass global.
- **Plugin LV2 autocontido** (`https://openstage.audio/plugins/openstage`):
  instrumento com entrada MIDI Atom/patch, notificações, carregamento de SFZ
  via worker, estado portátil e processamento em blocos; validado com
  `lv2lint -E warn`.
- **Módulo Kotlin Multiplatform `shared`**: modelos de `Performance` e presets,
  validação de domínio e de MIDI, JSON determinístico com
  `schemaVersion = 1`, mapeamento de parâmetros para a ABI C e MIDI Learn
  um-para-um com guarda contra realimentação.
- **Aplicativo Android/Compose**:
  - saída Oboe de baixa latência com AAudio/OpenSL ES e fallback
    Exclusive → Shared;
  - entrada MIDI via AMidi para dispositivos USB, BLE e virtuais, com hotplug
    e desconexão segura;
  - importação de SFZ via Storage Access Framework para armazenamento privado
    do app;
  - seleção de buffer `Auto`/`128`/`256`/`512` limitada ao bloco máximo
    pré-alocado;
  - telemetria sem bloqueio no callback (`callbackCount`, `lastCallbackUs`,
    `maxCallbackUs`, `xrunCount`, API ativa e modo de compartilhamento);
  - recuperação de erro de stream com `stage_reset()`, limpeza da fila MIDI e
    reabertura sem notas presas;
  - tela **Sobre e Licenças** com avisos GPL-3.0-or-later, setBfree
    GPL-2.0-or-later, libsfizz BSD-2-Clause, Oboe Apache-2.0 e instruções de
    acesso ao código-fonte correspondente.
- **Ambiente reproduzível**: `flake.nix` com GCC, Clang, CMake, Ninja, LV2,
  `lv2lint`, JDK/Gradle e Android SDK/NDK (x86_64-linux); build CMake e Gradle
  wrapper versionados. `scripts/verify-all.sh` executa a verificação completa
  com resumo por etapa.

## Verificação automatizada

Resultado da Fase 08 em 2026-12-24 (Clang/GCC no shell Nix):

- Clang + ASan/UBSan: configure/build, `ctest` **6/6** (inclui
  `openstage.lv2lint`) e `lv2lint -E warn` sem falhas;
- GCC: configure/build e `ctest` **6/6**;
- `./gradlew :shared:linuxX64Test`: aprovado;
- `./gradlew :shared:allTests`: aprovado;
- `./gradlew :android:testDebugUnitTest`: aprovado;
- `./gradlew :android:assembleDebug`: aprovado.

Para reproduzir todas as etapas:

```sh
nix develop
scripts/verify-all.sh
```

## Validação de bancada

O checklist de hardware Android (troca de buffer Auto/128/256/512, desconexão
de cabo USB MIDI durante execução, hot-swap de SFZ, Panic CC123 e leitura de
`callbackCount`/`maxCallbackUs`/`xrunCount`) está em
[`docs/hardware-qa.md`](hardware-qa.md). As evidências preenchidas devem ser
anexadas ao registro da release.

## Artefatos e limitações conhecidas

- APK de verificação: `android/build/outputs/apk/debug/android-debug.apk`
  (`applicationId audio.openstage.android`, `versionCode 1`, `versionName
  0.1.0`, `minSdk 29`, `targetSdk 35`, ABI `arm64-v8a`). Esta release usa o
  build **debug**; um APK release assinado não faz parte desta tag.
- Bundle LV2 gerado em `build-clang/lv2/openstage.lv2/` (ou `build-gcc/...`) e
  instalável via alvo `install` do CMake; requer as bibliotecas de sistema
  `lv2` e `sfizz` compatíveis.
- Fonte de SFZ e samples não são embutidos no APK; o usuário importa seus
  próprios instrumentos.

## Licenciamento e código-fonte correspondente

OpenStage é licenciado sob **GPL-3.0-or-later** (`LICENSE`). Avisos e textos
completos de terceiros estão em `THIRD_PARTY_NOTICES.md`,
`third_party/setBfree/COPYING` e `third_party/licenses/`.

O código-fonte correspondente aos binários desta release é a tag `v0.1.0`
deste repositório, publicada também como `openstage-0.1.0-source.tar.gz`
anexado aos artefatos da release e disponível em https://openstage.audio/.
Dependências pinadas: setBfree (revisão
`2f41983b5b535bda9b1b1db38a06da29d50ff557`, embutida em
`third_party/setBfree`), libsfizz 1.2.3 e Oboe 1.11.2 (FetchContent).
Solicitações de cópia do código-fonte correspondente:
maintainers@openstage.audio.

## Histórico coberto

`483e8e1` (esqueleto do motor) até `d87aeab` (telemetria Android, MIDI Learn e
documentos de release): 8 commits na branch `master`, incluindo integração
SFZ/setBfree/synth, rack de FX, bundle LV2, módulo `shared`/Nix Android, app
Android nativo e endurecimento de release.
