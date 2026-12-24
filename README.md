# OpenStage

[![CI](https://github.com/SEU_USUARIO/SEU_REPO/actions/workflows/ci.yml/badge.svg)](https://github.com/SEU_USUARIO/SEU_REPO/actions/workflows/ci.yml)
[![Release](https://github.com/SEU_USUARIO/SEU_REPO/actions/workflows/release.yml/badge.svg)](https://github.com/SEU_USUARIO/SEU_REPO/actions/workflows/release.yml)
[![SonarCloud](https://sonarcloud.io/api/project_badges/measure?project=SEU_PROJECT_KEY&metric=alert_status)](https://sonarcloud.io/dashboard?id=SEU_PROJECT_KEY)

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
- `third_party/licenses/` — textos de licença de libsfizz e Oboe.
- `scripts/` — verificação reprodutível (`scripts/verify-all.sh`).
- `docs/` — checklist de QA de hardware e notas de release.

## Ambiente reproduzível local (Nix)

O `flake.nix` é mantido para uso local/manual e fornece compiladores GCC e
Clang, CMake, Ninja, LV2/lv2lint, JDK, Gradle e, em `x86_64-linux`, Android
SDK/NDK. Os workflows do GitHub Actions não dependem de Nix/FlakeHub: eles
rodam em `ubuntu-latest` com ferramentas instaladas via `apt-get` e ações
nativas (veja [CI e SonarCloud](#ci-e-sonarcloud)).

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

No ambiente local (por exemplo, dentro de `nix develop`):

```sh
./gradlew :shared:linuxX64Test
./gradlew :shared:allTests
./gradlew :android:testDebugUnitTest
./gradlew :android:assembleDebug
```

### Verificação completa

Para executar todas as etapas acima em sequência, com resumo por etapa:

```sh
scripts/verify-all.sh
```

O script usa caminhos relativos ao repositório e reexecuta automaticamente via
`nix develop` quando o toolchain não está no ambiente atual. Também pode ser
chamado explicitamente com `nix develop --command scripts/verify-all.sh`.

A validação manual em dispositivo Android real (troca de buffer, hotplug de MIDI
USB, hot-swap de SFZ, Panic CC123 e telemetria) está descrita em
[`docs/hardware-qa.md`](docs/hardware-qa.md).

Em `x86_64-linux`, o shell Nix já exporta `ANDROID_HOME`, `ANDROID_SDK_ROOT` e
`ANDROID_NDK_HOME`. Em outras plataformas o alvo Android fica desabilitado até
que um SDK válido seja configurado.

## CI e SonarCloud

Os workflows em `.github/workflows/` rodam em `ubuntu-latest` com toolchain
nativa via `apt-get`, sem Nix/FlakeHub; o `flake.nix` permanece apenas para o
fluxo local/manual. Como `libsfizz` não existe no apt do Ubuntu, os builds
CMake passam `-DOPENSTAGE_FORCE_FETCH_SFIZZ=ON` e compilam a versão pinada
(sfizz 1.2.3) via FetchContent. O `lv2lint` também não é empacotado no apt do
Ubuntu; quando o pacote não está disponível, o CI compila o release pinado
0.16.2 a partir do código-fonte.

- `ci.yml` (push e pull request): `core-linux` instala `clang`, `g++`, CMake,
  Ninja, `pkg-config`, `lv2-dev`, `liblilv-dev`, `libsndfile1-dev` e `lv2lint`
  via `apt-get` (ou build local do `lv2lint`), depois compila e testa Clang
  Release/ASan/UBSan (`ctest` + `lv2lint -E warn`) e GCC (`ctest`);
  `kotlin-android` configura JDK 17 (`actions/setup-java`), Android
  SDK/NDK/CMake (`android-actions/setup-android`) e Gradle com cache
  (`gradle/actions/setup-gradle`), executando `:shared:allTests`,
  `:android:testDebugUnitTest` e `:android:assembleDebug`, publicando o APK
  debug como artifact.
- `release.yml` (tags `v*`): compila o bundle LV2 em Release sem sanitizers e o
  APK debug em `ubuntu-latest` nativo, empacota `LICENSE`,
  `THIRD_PARTY_NOTICES.md` e `third_party/licenses/`, gera o tarball do
  código-fonte correspondente (`git archive` da tag) e publica os assets e
  avisos de licença na GitHub Release com as notas de release.
- `sonar.yml` + `sonar-project.properties`: analisa C/C++ (`core/`, `lv2/`) e
  Kotlin (`shared/`, `android/`) no SonarQube Cloud, gerando
  `build-sonar/compile_commands.json` com CMake nativo
  (`-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`), sem Nix, e excluindo `third_party/` e
  caches/diretórios de build nativos (`.gradle/`, `.kotlin/`, `.cxx/`,
  `build*/`, `build-sonar/`, `android/build/`, etc.). O scan é ignorado em PRs
  de forks sem `SONAR_TOKEN`.

Para habilitar o SonarCloud no repositório:

1. Crie o projeto no SonarQube Cloud e copie a organização/project key.
2. Em **Settings → Secrets and variables → Actions**, adicione o secret
   `SONAR_TOKEN` (token de análise) e, opcionalmente, as variables
   `SONAR_ORGANIZATION` e `SONAR_PROJECT_KEY` (padrões: owner do repositório e
   `openstage`).
3. Substitua `SEU_USUARIO/SEU_REPO` e `SEU_PROJECT_KEY` nos badges acima pelos
   valores reais do repositório e do projeto.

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
- tela **Sobre e Licenças** com avisos GPL-3.0-or-later, setBfree GPL-2.0-or-later,
  libsfizz BSD-2-Clause, Oboe Apache-2.0 e instruções de acesso ao código-fonte.

## Licenciamento

OpenStage é distribuído sob **GPL-3.0-or-later**; veja `LICENSE`. Avisos,
origens e textos de licença das dependências de terceiros estão em
`THIRD_PARTY_NOTICES.md`, `third_party/setBfree/COPYING` e
`third_party/licenses/`.
