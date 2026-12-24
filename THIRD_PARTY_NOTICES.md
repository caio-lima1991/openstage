# Avisos de Terceiros

OpenStage é distribuído sob **GPL-3.0-or-later** (`LICENSE`). Componentes de
terceiros incluídos ou vinculados:

| Componente | Uso | Licença | Código-fonte / notas |
| --- | --- | --- | --- |
| OpenStage | Aplicativo Android, motor DSP, plugin LV2 e pontes nativas | GPL-3.0-or-later | `LICENSE`; tag `v0.1.0` no repositório público do projeto |
| setBfree | Modelagem de órgão tonewheel (`third_party/setBfree`) | GPL-2.0-or-later (texto GPLv2 em `COPYING`) | `third_party/setBfree/COPYING`; https://github.com/pantherb/setBfree (revisão fixada no `core/CMakeLists.txt`: `2f41983b5b535bda9b1b1db38a06da29d50ff557`) |
| libsfizz | Reprodução de instrumentos SFZ | BSD-2-Clause | `third_party/licenses/libsfizz-BSD-2-Clause.txt`; https://github.com/sfztools/sfizz (tag `1.2.3`) |
| Oboe | Saída de áudio AAudio/OpenSL ES no Android | Apache-2.0 | `third_party/licenses/Oboe-Apache-2.0.txt`; https://github.com/google/oboe (tag `1.11.2`) |

Dependências Android resolvidas pelo Gradle (Kotlin, AndroidX/Compose,
kotlinx.coroutines e kotlinx.serialization) são distribuídas sob Apache-2.0;
os metadados e avisos completos constam dos artefatos Maven correspondentes.
Dependências internas do upstream do libsfizz mantêm as licenças declaradas no
próprio repositório da tag `1.2.3`.

## Código-fonte correspondente (v0.1.0)

O APK Android e o bundle LV2 distribuídos como `v0.1.0` correspondem exatamente
à tag `v0.1.0` do repositório público do OpenStage. Essa tag contém todo o
código-fonte correspondente: motor DSP em C++/C, plugin LV2, módulo Kotlin
Multiplatform, aplicativo Android, testes, arquivos de build (`CMakeLists.txt`,
`flake.nix`, `flake.lock`, Gradle wrapper) e os avisos de licença.

As dependências de terceiros não embutidas no repositório são obtidas dos
endereços e tags fixados acima (`setBfree` já está embutido em
`third_party/setBfree`; `libsfizz 1.2.3` e `Oboe 1.11.2` são baixados pelo
CMake FetchContent durante o build).

O código-fonte correspondente está disponível sem custo em
https://openstage.audio/ e no repositório público do projeto (tag `v0.1.0`),
além do arquivo `openstage-0.1.0-source.tar.gz` anexado aos artefatos da
release. Para solicitar uma cópia do código-fonte correspondente ou esclarecer
dúvidas de licenciamento, contate maintainers@openstage.audio.
