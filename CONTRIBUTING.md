# Contribuindo com o OpenStage

Obrigado pelo interesse. Contribuições de código, documentação, testes e
relatos de bugs são bem-vindas.

## Licença e proveniência

- O projeto é licenciado sob GPL-3.0-or-later (`SPDX-License-Identifier:
  GPL-3.0-or-later` no topo dos arquivos).
- Ao enviar uma contribuição, você concorda em licenciá-la nos mesmos termos.
- Não adicione dependências incompatíveis com GPL-3.0-or-later sem atualizar
  `THIRD_PARTY_NOTICES.md` e a tela **Sobre e Licenças** do Android.

## Ambiente e verificações

Use o shell reproduzível:

```sh
nix develop
```

Antes de abrir um pull request, execute a verificação completa:

```sh
scripts/verify-all.sh
```

Ou, manualmente, dentro de `nix develop`:

```sh
# C++ com Clang + ASan/UBSan
cmake -S . -B build-clang -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DOPENSTAGE_ENABLE_SANITIZERS=ON
cmake --build build-clang
ctest --test-dir build-clang --output-on-failure

# C++ com GCC
cmake -S . -B build-gcc -G Ninja \
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build-gcc
ctest --test-dir build-gcc --output-on-failure

# LV2
lv2lint -I build-clang/lv2/openstage.lv2 -E warn https://openstage.audio/plugins/openstage

# Kotlin/Multiplatform e Android
./gradlew :shared:linuxX64Test
./gradlew :shared:allTests
./gradlew :android:testDebugUnitTest
./gradlew :android:assembleDebug
```

## Regras de tempo real

O callback de áudio (`AndroidAudioEngine::onAudioReady` e o motor DSP) não pode:

- alocar ou liberar memória no heap;
- bloquear em mutex, I/O ou JNI;
- executar operações não limitadas.

Telemetria deve usar `std::atomic` e operações lock-free. Parâmetros e
mapeamentos são aplicados apenas em threads de controle.

## Modelo de dados e compatibilidade

- `Performance` usa JSON determinístico com `schemaVersion = 1`.
- Campos opcionais novos devem ter defaults seguros e preservar a leitura de
  arquivos existentes; mudanças incompatíveis exigem migração explícita e
  testes de serialização.
- Valide toda entrada externa (MIDI, JSON, limites de parâmetros) com erros
  claros em `PerformanceValidator`/`MidiCcValidator`.

## MIDI Learn

- Mantenha o mapeamento um-para-um: um CC por parâmetro e um parâmetro por CC.
- Não crie caminhos de realimentação; use `MidiCcMap.withBinding` e
  `MidiCcFeedbackGuard` para ignorar ecos e entradas repetidas.
- Adicione testes em `shared/src/commonTest` para novos alvos de CC.

## Higiene antes de commits públicos

- Nunca inclua credenciais, tokens, keystores, `local.properties` ou caminhos
  absolutos da máquina em arquivos versionados.
- Diretórios de build (`.cxx/`, `build*/`, `.gradle/`, `.kotlin/`) não devem ser
  commitados; mantenha-os fora do índice do Git.
- Verifique o diff completo antes de enviar.
