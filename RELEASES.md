# Processo de Release

O objetivo é uma release pública reproduzível, sem artefatos locais e com
avisos de licença verificados.

## Checklist

1. **Árvore limpa**
   ```sh
   git status --short
   git diff --check
   ```
2. **Auditoria de segredos e caminhos locais**
   - Procure credenciais, tokens, keystores, `local.properties` e caminhos
     absolutos de diretórios de usuário/`C:` em arquivos versionados, além de
     termos como `PRIVATE KEY`, `password`, `secret` e `token` (correspondências
     na licença GPL, se houver, são texto legal e devem ser revisadas
     manualmente).
   - Confirme que `build*/`, `**/build/`, `**/.cxx/`, `.gradle/`, `.kotlin/` e
     `result*` não estão rastreados.
3. **Build e testes reprodutíveis via `nix develop`**
   ```sh
   nix develop
   cmake -S . -B build-clang -G Ninja \
     -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
     -DOPENSTAGE_ENABLE_SANITIZERS=ON
   cmake --build build-clang
   ctest --test-dir build-clang --output-on-failure
   lv2lint -I build-clang/lv2/openstage.lv2 -E warn https://openstage.audio/plugins/openstage

   cmake -S . -B build-gcc -G Ninja \
     -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
   cmake --build build-gcc
   ctest --test-dir build-gcc --output-on-failure

   ./gradlew :shared:allTests
   ./gradlew :android:assembleDebug
   ./gradlew :android:testDebugUnitTest
   ```
4. **Licenças**
   - `LICENSE` contém GPL-3.0.
   - `THIRD_PARTY_NOTICES.md` lista GPL-3.0-or-later (OpenStage), GPL-2.0
     (setBfree), BSD-2-Clause (libsfizz) e Apache-2.0 (Oboe).
   - `third_party/setBfree/COPYING` está presente.
   - A tela Android **Sobre e Licenças** exibe as mesmas licenças e instruções
     de acesso ao código-fonte correspondente.
5. **Versão**
   - Atualize `version` em `CMakeLists.txt`/`flake.nix` e `versionName`/
     `versionCode` em `android/build.gradle.kts`.
   - Registre a versão e as mudanças neste arquivo (ou nas notas da release).
6. **Tag e publicação**
   - Crie uma tag anotada e publique o código-fonte correspondente à build
     distribuída (GPLv3 exige disponibilização do código-fonte).
   - Anexe/forneça o APK debug ou release e o bundle LV2 com os avisos de
     licença.

## Notas — 0.1.0

- Base inicial: motor DSP (SFZ, setBfree, synth, FX), plugin LV2, app Android
  com Oboe/AMidi, MIDI Learn persistido em JSON `schemaVersion = 1`,
  telemetria RT sem alocação, seleção de buffer e recuperação segura de stream.
