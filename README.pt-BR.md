# xbox-native

![xbox-native](docs/assets/xbox-native-banner.png)

[English](README.md)

Projeto de recompilação nativa offline para o **Xbox original**. O objetivo é iniciar os jogos pela dashboard original, preservar os saves e voltar à mesma sessão.

<p align="center">
  <img src="docs/assets/screenshots/half-life-2-train.png" alt="Half-Life 2 no trem para a Cidade 17" width="49%" />
  <img src="docs/assets/screenshots/underground-2-race.png" alt="Corrida noturna em Need for Speed Underground 2" width="49%" />
</p>

*Half-Life 2 e Need for Speed Underground 2 no runtime AOT experimental, em 28 de dezembro de 2026.*

O [runtime para Windows x64](STATUS.md) também inicia a dashboard original. Nos testes, foi possível jogar Mortal Kombat Shaolin Monks. A compatibilidade e o retorno à dashboard variam por jogo.

[Baixar a prévia para Windows](https://github.com/fabegalo/xbox-native/releases) · [Guia de instalação](https://fabegalo.github.io/native-projects/pt-br/tutorials/#xbox-native)

A prévia v0.9.0 abre uma janela de comandos. Extraia o ZIP completo, abra `xbox-native.exe` e digite `check`. O launcher gráfico descrito abaixo foi adicionado depois dessa prévia.

## Compilar o projeto

Use um compilador C++20 e Python 3.12+. O script verifica o CMake e o CTest 4.5.2 da Kitware em `.local/toolchains`. No PowerShell do Windows, execute `$env:PATH = "$(python src/aot/bootstrap_cmake.py);$env:PATH"` antes dos comandos do CMake. No Linux, instale também o pacote de desenvolvimento do OpenSSL (libcrypto 1.1 ou superior). Na raiz do repositório, com um gerador de configuração única como o Ninja, execute

```sh
cmake_bin="$(python3 src/aot/bootstrap_cmake.py)" && export PATH="$cmake_bin:$PATH"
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

## Launcher desktop

No Windows x64, o **xbox-launcher.exe** mantém uma biblioteca dos seus discos, jogos extraídos e dashboards, prepara cada um e inicia as sessões. Ele acompanha os pacotes gerados a partir desta revisão.

- O launcher busca as capas pelo ID do jogo no [MobCat](https://mobcat.zip/XboxIDs/CoverFlow.php) e as guarda para uso offline. Você pode desativar os downloads em **Configurações**. Uma imagem com o mesmo nome do disco ou da pasta extraída, ao lado dele ou na subpasta `covers/`, tem prioridade.
- **Preparar** copia a mídia, traduz o código e o compila. Também executa cada executável sem som e sem janela por alguns segundos para descobrir código. Deixe espaço livre para uma cópia completa do disco.
- **Jogar** inicia a sessão preparada. Em **Sistema**, a dashboard original é preparada e iniciada da mesma forma.
- Com uma dashboard aberta, escolha um jogo preparado na barra inferior para inserir o disco. A dashboard inicia o jogo, e **Ejetar** volta para ela. **Disco ao iniciar**, em **Sistema**, começa com o disco já na unidade.
- Use um controle compatível com Xbox ou o teclado: setas para o direcional, **Z** e **X** para A e B, **C** e **V** para X e Y, **Enter** para Start, **Backspace** para Back, **WASD** e **IJKL** para os analógicos, **1** e **3** para os gatilhos, **Q** e **E** para White e Black.
- Preparar de novo mantém os saves. Biblioteca, sessões e saves ficam na pasta `.local`; os originais são apenas lidos.

Estar identificado ou preparado não significa que o jogo seja jogável. A primeira preparação oferece o instalador da Microsoft quando faltam as ferramentas C++ do Visual Studio 2022.

Para compilar, instale o kit Qt 6.12.1 fixado com `python .github/release/qt.py kit` (exige o 7-Zip no `PATH`) e passe o caminho impresso em `CMAKE_PREFIX_PATH`. `-DXBOX_LAUNCHER=ON` exige o launcher e `OFF` o ignora; por padrão, ele é compilado quando o CMake encontra o Qt 6.5 ou superior. Em um checkout, instale a build `win-amd64` em `.local/install` para ter as ferramentas de preparação.

[Estado do projeto](STATUS.md) · [BSD 3-Clause](LICENSE)
