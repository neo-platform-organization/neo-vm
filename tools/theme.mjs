import {readFileSync,writeFileSync} from 'node:fs';
const [source,output]=process.argv.slice(2);
const document=JSON.parse(readFileSync(source,'utf8'));
function rgb(value) { if(!/^#[a-f0-9]{6}([a-f0-9]{2})?$/i.test(value))throw Error('Invalid theme color'); return '0x'+value.slice(1,7); }
function alpha(value) { return value.length===9 ? parseInt(value.slice(7),16) : 255; }
let text='/* Generated from the supplied Nightash colors.json by make theme-assets. */\n';
for(const name of ['light','dark']) {
    const t=document[name],a=t.accents,w=t.wallpaper;
    const fields={ink:t.ink,muted:t.muted,paper:t.paper,highlight:t.highlight,edge:t.edge,top:t.metalTop,bottom:t.metalBottom,
        shadow:t.shadow,glass:t.translucentPanel,blue:a.filesAndNavigation,green:a.researchAudioAndFocus,
        purple:a.creative,amber:a.notesAndPersonal,wall_top:w.baseStart,wall_bottom:w.baseEnd,wall_cool:w.upperRight,wall_warm:w.lowerLeft};
    text+=`const neo_ui_theme neo_theme_${name}={\n`;
    for(const [key,value] of Object.entries(fields)) text+=`    .${key}=${rgb(value)},\n`;
    text+=`    .highlight_alpha=${alpha(t.highlight)},.shadow_alpha=${alpha(t.shadow)},.glass_alpha=${alpha(t.translucentPanel)},\n`;
    text+=`    .error=${name==='dark'?'0xeea28f':'0x9d4b39'}\n};\n`;
}
writeFileSync(output,text);
