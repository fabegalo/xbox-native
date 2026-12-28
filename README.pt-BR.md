# xbox-native

![xbox-native](docs/assets/xbox-native-banner.png)

[English](README.md)

Projeto de recompilação nativa offline para o **Xbox original**. O objetivo é iniciar os jogos pela dashboard original, preservar os saves e voltar à mesma sessão.

**Em desenvolvimento inicial.** A ferramenta de linha de comando identifica executáveis do Xbox. O [fluxo AOT experimental para Windows x64](STATUS.md) inicia a dashboard original a partir da mídia extraída. A abertura de jogos e o retorno ao menu seguem em desenvolvimento.

## Criar a biblioteca

Use CMake 3.20 ou superior e um compilador C++20. No Linux, instale também o pacote de desenvolvimento do OpenSSL (libcrypto 1.1 ou superior). Na raiz do repositório, com um gerador de configuração única como o Ninja, execute

```sh
cmake -S . -B .local/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build .local/build
ctest --test-dir .local/build --output-on-failure
.local/build/xbox-native init .
```

Com o Visual Studio, omita `-G Ninja`, compile com `--config Release`, teste com `-C Release` e execute `.local/build/Release/xbox-native.exe init .`.

| Pasta | O que colocar |
| --- | --- |
| `games/` | Imagens de disco ou jogos extraídos, um diretório por jogo extraído |
| `bios/` | Cópias das BIOS do Xbox original, separadas por revisão |

Para usar outra pasta gravável, substitua o `.` depois de `init` pelo caminho desejado. Repetir o comando preserva os arquivos existentes. O Git ignora as duas pastas de entrada na raiz do repositório. Mantenha os originais e os dados pessoais em privado.

Use `xbox-native inspect <caminho>` com um XBE, uma pasta com `default.xbe` ou uma imagem XDVDFS sem compressão. A ferramenta lê título, ID, versão, máscara de região e número de seções sem extrair o disco. A identificação não comprova que o jogo roda.

Use `xbox-native identify <caminho>` para calcular o SHA-256 do executável. O mesmo XBE tem a mesma identidade na pasta ou no disco. Os demais arquivos do jogo e do sistema são entradas separadas.

Use `xbox-native dashboard <disco.qcow2>` para identificar `C:\xboxdash.xbe` em um HD independente QCOW2 v3 sem montá-lo. O nome do arquivo por si só não confirma a presença da dashboard original da Microsoft.

[Estado do projeto](STATUS.md) · [BSD 3-Clause](LICENSE)
