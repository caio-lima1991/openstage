# OpenStage

OpenStage é um palco open source para teclado: motor DSP em C++20 com piano
SFZ (libsfizz), órgão tonewheel (setBfree), sintetizador PolyBLEP e rack de
efeitos, além de plugin LV2 e aplicativo Android com saída de baixa latência
via Oboe (AAudio/OpenSL ES) e MIDI USB/BLE/Virtual.

## Estrutura

- `core/` — ABI C público (`core/include/openstage/stage_dsp.h`) e motor DSP.
- `lv2/` — bundle LV2 autocontido.
- `shared/` — modelos Kotlin Multiplatform, validação, JSON determinístico e
  mapeamento de parâmetros (incluindo MIDI Learn).
- `android/` — aplicativo Android/Compose, ponte JNI, Oboe e AMidi.
- `third_party/setBfree/` — subconjunto DSP embutido do setBfree.

## Ambiente reproduzível

O ambiente de desenvolvimento é fornecido pelo `flake.nix` (compiladores GCC e
Clang, CMake, Ninja, LV2/lv2lint, JDK, Gradle e, em `x86_64-linux`, Android
SDK/NDK):

```sh
nix develop
```

### Motor C++ e plugin LV2

Build com Clang + AddressSanitizer/UBSan:

```sh
cmake -S . -B build-clang -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DOPENSTAGE_ENABLE_SANITIZERS=ON
cmake --build build-clang
ctest --test-dir build-clang --output-on-failure
```

Build com GCC e testes sem sanitizers:

```sh
cmake -S . -B build-gcc -G Ninja \
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build-gcc
ctest --test-dir build-gcc --output-on-failure
```

Validação explícita do bundle LV2 (também registrada como teste `openstage.lv2lint`):

```sh
lv2lint -I build-clang/lv2/openstage.lv2 -E warn https://openstage.audio/plugins/openstage
```

### Kotlin compartilhado e Android

Dentro de `nix develop`:

```sh
./gradlew :shared:allTests
./gradlew :android:assembleDebug
./gradlew :android:testDebugUnitTest
```

Em `x86_64-linux`, o shell Nix já exporta `ANDROID_HOME`, `ANDROID_SDK_ROOT` e
`ANDROID_NDK_HOME`. Em outras plataformas o alvo Android fica desabilitado até
que um SDK válido seja configurado.

## Android

O aplicativo oferece:

- três slots (Piano SFZ, Organ e Synth) com layer/split e importação de SFZ;
- rack de FX e até 9 drawbars de órgão;
- MIDI Learn por CC para volumes dos slots, drawbars, cutoff do synth e bypass
  de FX, persistido no `Performance` (JSON `schemaVersion = 1`);
- telemetria sem bloqueio do callback de áudio: xruns, contagem de callbacks,
  tempo do último/máximo callback, API ativa (`AAudio`/`OpenSLES`) e modo de
  compartilhamento (`Exclusive`/`Shared`);
- seleção de buffer de callback (`Auto`, `128`, `256`, `512`), limitada ao
  `max_block_size` pré-alocado do motor;
- recuperação segura após erro de stream com `stage_reset()` e limpeza da fila
  MIDI, evitando notas presas;
- tela **Sobre e Licenças** com avisos GPL-3.0-or-later, setBfree GPLv2,
  libsfizz BSD-2-Clause, Oboe Apache-2.0 e instruções de acesso ao código-fonte.

## Licenciamento

OpenStage é distribuído sob **GPL-3.0-or-later**; veja `LICENSE`. Avisos e
origens das dependências de terceiros estão em `THIRD_PARTY_NOTICES.md` e
`third_party/setBfree/COPYING`.
