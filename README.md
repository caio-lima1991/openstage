# OpenStage

[![CI](https://github.com/caio-lima1991/openstage/actions/workflows/ci.yml/badge.svg)](https://github.com/caio-lima1991/openstage/actions/workflows/ci.yml)
[![Release](https://github.com/caio-lima1991/openstage/actions/workflows/release.yml/badge.svg)](https://github.com/caio-lima1991/openstage/actions/workflows/release.yml)
[![SonarCloud](https://sonarcloud.io/api/project_badges/measure?project=caio-lima1991_openstage&metric=alert_status)](https://sonarcloud.io/dashboard?id=caio-lima1991_openstage)

**Um palco aberto, determinístico e de baixa latência para tecladistas — do estúdio Linux ao celular Android.**

O OpenStage reúne três motores sonoros clássicos (piano SFZ, órgão tonewheel e sintetizador PolyBLEP) em um único núcleo DSP em C++20, entregue como **plugin LV2** autocontido e como **aplicativo Android** otimizado para performance ao vivo via Oboe (`AAudio` / `OpenSL ES`) e MIDI USB/BLE/Virtual[cite: 2].

---

## Para quem é o OpenStage

- **Tecladistas e músicos ao vivo** que querem transformar um controlador MIDI em um workstation leve, confiável e sem depender de assinaturas ou ecossistemas fechados[cite: 2].
- **Produtores e usuários de Linux Audio** que buscam um plugin LV2 único, autocontido e validado com `lv2lint` para compor, ensaiar e tocar[cite: 2].
- **Desenvolvedores de áudio** interessados em uma arquitetura limpa que separa o motor DSP em C++20 (com ABI C pública) da interface multiplataforma em Kotlin/Compose[cite: 2].

---

## Por que o OpenStage se destaca

- **Três instrumentos em um único palco:** Piano SFZ (`libsfizz`), Órgão tonewheel (`setBfree` com até 9 drawbars) e Sintetizador PolyBLEP, com suporte a **layer/split**, rack de efeitos e importação de bibliotecas SFZ[cite: 2].
- **Projetado para performance real (e não só para demo):**
  - Baixa latência no Android via **Oboe** (`AAudio` / `OpenSL ES`) com seleção de buffer (`Auto`, `128`, `256`, `512`) limitada ao `max_block_size` pré-alocado[cite: 2].
  - **Telemetria sem bloqueio** no callback de áudio: monitora *xruns*, contagem de callbacks, tempo do último/máximo callback, API ativa e modo de compartilhamento (`Exclusive`/`Shared`)[cite: 2].
  - **Recuperação segura contra notas presas:** erro de stream dispara `stage_reset()` e limpeza da fila MIDI automaticamente[cite: 2].
- **MIDI Learn e persistência determinística:** mapeamento por CC para volumes dos slots, drawbars, cutoff do synth e bypass de FX, salvo em JSON determinístico (`schemaVersion = 1`) compartilhado via Kotlin Multiplatform[cite: 2].
- **Engenharia verificável:** sanitizers (`ASan`/`UBSan`) em Clang, build GCC, validação `lv2lint`, testes unitários Kotlin/Android e análise contínua via SonarCloud[cite: 2].

---

## Arquitetura do Projeto

O sistema é dividido para que o núcleo de áudio não dependa de UI, plataforma ou alocações dinâmicas em tempo real:

| Módulo | Papel |
| :--- | :--- |
| `core/` | Motor DSP em C++20 e ABI C pública (`core/include/openstage/stage_dsp.h`)[cite: 2]. |
| `lv2/` | Bundle LV2 autocontido para DAWs e hosts Linux[cite: 2]. |
| `shared/` | Modelos Kotlin Multiplatform, validação, JSON determinístico e mapeamento de parâmetros / MIDI Learn[cite: 2]. |
| `android/` | Aplicativo Android (Jetpack Compose), ponte JNI, saída de áudio via Oboe e MIDI via AMidi[cite: 2]. |
| `third_party/` | Subconjunto DSP embutido do `setBfree` e textos de licença (`libsfizz`, `Oboe`)[cite: 2]. |
| `scripts/` | Verificação reprodutível de ponta a ponta (`scripts/verify-all.sh`)[cite: 2]. |
| `docs/` | Checklist de QA em hardware real e notas de release[cite: 2]. |

---

## Começando (Desenvolvimento Local)

### Ambiente reproduzível com Nix (recomendado para uso local)

O `flake.nix` fornece GCC, Clang, CMake, Ninja, LV2/`lv2lint`, JDK, Gradle e (em `x86_64-linux`) Android SDK/NDK já exportados via `ANDROID_HOME`, `ANDROID_SDK_ROOT` e `ANDROID_NDK_HOME`[cite: 2].

```sh
nix develop
```

### Verificação completa em um comando

Para compilar e testar o motor C++, validar o bundle LV2 e rodar os testes Kotlin/Android em sequência:

```sh
scripts/verify-all.sh
```

*(O script reexecuta automaticamente via `nix develop` caso o toolchain não esteja no `PATH` atual[cite: 2].)*

---

## Build Manual por Camada

### Motor C++20 e Plugin LV2

**Clang + AddressSanitizer/UBSan:**
```sh
cmake -S . -B build-clang -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DOPENSTAGE_ENABLE_SANITIZERS=ON
cmake --build build-clang
ctest --test-dir build-clang --output-on-failure
```

**GCC (sem sanitizers):**
```sh
cmake -S . -B build-gcc -G Ninja \
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build-gcc
ctest --test-dir build-gcc --output-on-failure
```

**Validação explícita do bundle LV2:**
```sh
lv2lint -I build-clang/lv2/openstage.lv2 -E warn [https://openstage.audio/plugins/openstage](https://openstage.audio/plugins/openstage)
```

### Kotlin Multiplatform e Android

```sh
./gradlew :shared:linuxX64Test
./gradlew :shared:allTests
./gradlew :android:testDebugUnitTest
./gradlew :android:assembleDebug
```

Para o roteiro de testes manuais em dispositivo físico (troca de buffer, hotplug de MIDI USB, hot-swap de SFZ, Panic CC123 e telemetria), consulte [`docs/hardware-qa.md`](docs/hardware-qa.md)[cite: 2].

---

## CI, Release e Qualidade

Os workflows em `.github/workflows/` rodam em `ubuntu-latest` nativo (via `apt-get`, sem Nix/FlakeHub)[cite: 2]. Como `libsfizz` e `lv2lint` não estão disponíveis no apt padrão do Ubuntu, o CI compila versões pinadas automaticamente (`sfizz 1.2.3` via `FetchContent` com `-DOPENSTAGE_FORCE_FETCH_SFIZZ=ON` e `lv2lint 0.16.2`)[cite: 2].

- **`ci.yml` (push / PR):**
  - `core-linux`: compila e testa Clang (Release + ASan/UBSan + `lv2lint -E warn`) e GCC (`ctest`)[cite: 2].
  - `kotlin-android`: executa `:shared:allTests`, `:android:testDebugUnitTest`, `:android:assembleDebug` e publica o APK debug como artifact[cite: 2].
- **`release.yml` (tags `v*`):** compila o bundle LV2 em Release (sem sanitizers) e o APK debug, empacota `LICENSE`, `THIRD_PARTY_NOTICES.md`, `third_party/licenses/` e o tarball do código-fonte da tag na GitHub Release[cite: 2].
- **`sonar.yml` + `sonar-project.properties`:** analisa C/C++ (`core/`, `lv2/`) e Kotlin (`shared/`, `android/`) no SonarQube Cloud usando `build-sonar/compile_commands.json`[cite: 2]. Ignorado em PRs de forks sem `SONAR_TOKEN`[cite: 2].

### Configurando o SonarCloud no seu fork
1. Crie o projeto no SonarQube Cloud e copie a organização/project key[cite: 2].
2. Em **Settings → Secrets and variables → Actions**, adicione o secret `SONAR_TOKEN` e, opcionalmente, as variables `SONAR_ORGANIZATION` e `SONAR_PROJECT_KEY`[cite: 2].
3. Atualize `SEU_USUARIO/SEU_REPO` e `SEU_PROJECT_KEY` nos badges no topo deste README[cite: 2].

---

## Licenciamento e Créditos

OpenStage é software livre distribuído sob **GPL-3.0-or-later** (veja `LICENSE`)[cite: 2]. As licenças e avisos das dependências de terceiros — **setBfree** (GPL-2.0-or-later), **libsfizz** (BSD-2-Clause) e **Oboe** (Apache-2.0) — estão documentados em `THIRD_PARTY_NOTICES.md`, `third_party/setBfree/COPYING`, `third_party/licenses/` e na tela **Sobre e Licenças** do aplicativo Android[cite: 2].