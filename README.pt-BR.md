# BassLayerAlign
*by Unstop* · [English](README.md)

Cola qualquer layer (bass shots, um segundo synth) no bass principal, pra soar como um bass só. VST3 para Windows 64 bits.

![BassLayerAlign](docs/screenshot.png)

## Instalar
Baixe o **BassLayerAlign-Setup.exe** na [última versão](https://github.com/brunoherrman/basslayeralign/releases/latest), feche a DAW e execute. O instalador ainda não tem certificado pago, então o Windows pode avisar. As próximas versões chegam pelo botão de update do plugin.

## Usar
- **No layer** (`On layer`): coloque no layer ou no grupo dos shots e escolha o bass principal no sidechain. Deixe o AUTO ligado. O grave fica só com o bass, e o EVEN deixa os hits parelhos.
- **No bass** (`On bass`): nivela as notas. Um ganho fixo por nota, trocado só entre notas; fase e timbre não mudam. Não precisa de sidechain.
- **No kick** (`Kick tap`): não mexe no som; mostra o kick na tela Wave da outra cópia.

`Mix` tem 360 ms de latência (530 ms com Tune), que a DAW compensa. `Live` tem latência zero e faz menos.

## Limites
- Usado só no Ableton Live até agora. Não tem versão pra Mac.
- Notas totalmente coladas, sem espaço, são mais difíceis de separar; o EVEN pode deixar algumas como estão.

Pra contribuir, veja [CONTRIBUTING](CONTRIBUTING.md). Licença [AGPL-3.0](LICENSE).
