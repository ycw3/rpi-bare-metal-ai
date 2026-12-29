// Shared by the walkthrough pages: stepping through journeys and showing the source.
//
// The page has to define these first:
//   D             what build.py adds: the source files, the commit, the font
//   J             the journeys, each with a list of steps
//   drawPanel(s)  fills the panel that shows the state of the machine after step s

const KEYWORDS=/^(static|_Noreturn|hidden|weak|register|pid_t|ssize_t|uintptr_t|int32_t|int64_t|uint16_t|void|const|char|int|unsigned|long|short|bool|if|else|while|for|do|return|switch|case|default|break|continue|struct|enum|extern|volatile|inline|true|false|sizeof|uint8_t|uint32_t|uint64_t|size_t|va_list|KEEP|ALIGN|ENTRY|SECTIONS|PHDRS|cpsid|svc|swi|tst|mov|mcr|mrc|orr|ldr|cmp|strlo|blo|bl|b)$/;
// For scripts: how a comment starts, and the keywords.
const SCRIPTS={
 lua:['--',/^(and|break|do|else|elseif|end|for|function|if|in|local|not|or|repeat|return|then|until|while|true|false|nil)$/],
 py:['#',/^(and|as|break|class|continue|def|elif|else|except|finally|for|from|if|import|in|is|lambda|not|or|pass|raise|return|try|while|with|True|False|None)$/]};
const cache={};
function paint(f){
 if(cache[f])return cache[f];
 const script=SCRIPTS[f.split('.').pop()],KW=script?script[1]:KEYWORDS;
 const re=script?new RegExp(`(${script[0]}.*)|("(?:\\\\.|[^"\\\\])*"|'(?:\\\\.|[^'\\\\])*')|($^)|(\\b\\d+\\w*)|([A-Za-z_]\\w*)`,'g'):/(\.txt|Makefile)$/.test(f)?/(#.*)/g:/(\/\*[\s\S]*?\*\/|\/\/.*)|("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')|(^[ \t]*#[ \t]*\w+)|(\b0x[0-9A-Fa-f]+\w*|\b\d+\w*)|([A-Za-z_]\w*)/gm;
 let o='',i=0;const src=D.src[f],w=(c,s)=>s.split('\n').map(x=>`<span class="${c}">${esc(x)}</span>`).join('\n');
 for(const m of src.matchAll(re)){o+=esc(src.slice(i,m.index));i=m.index+m[0].length;
  const c=m[1]?'c':m[2]?'s':m[3]?'p':m[4]?'n':KW.test(m[0])?'k':'';o+=c?w(c,m[0]):esc(m[0])}
 return cache[f]=(o+esc(src.slice(i))).replace(/\n$/,'').split('\n')}

let j=0,k=0; // the current journey and step
function show(focus){
 const S=J[j].steps,s=S[k];
 document.querySelectorAll('#tabs button').forEach((b,i)=>b.setAttribute('aria-pressed',i==j));
 $('list').innerHTML=S.map((s,i)=>`<li><button data-i="${i}" style="--d:${s.d}"${i==k?' aria-current="step"':''}>${esc(s.t)}<code>${esc(s.c)}</code></button></li>`).join('');
 if(focus)$('list').children[k].firstChild.focus({preventScroll:true});
 $('count').textContent=`Step ${k+1} of ${S.length}`;$('prev').disabled=!k&&!j;$('next').disabled=k==S.length-1&&j==J.length-1;
 $('next').textContent=k==S.length-1&&j<J.length-1?'Next journey':'Next';
 $('title').textContent=s.t;$('text').textContent=s.x;
 if($('chain'))$('chain').innerHTML=s.q.map((q,i)=>i==s.q.length-1?`<span><b>${esc(q)}</b></span>`:`<span>${esc(q)}</span>`).join('')||'<span>Before our code runs</span>';
 const first=s.l[0][0],last=s.l[0][1];
 const musl=s.f.startsWith('musl/')&&s.f.slice(5); // the C library's files have a home of their own
 $('file').textContent=musl?'musl-1.2.6/'+musl:'zero/'+s.f;
 $('file').href=musl?`https://git.musl-libc.org/cgit/musl/tree/${musl}?h=v1.2.6#n${first}`:`https://github.com/ycw3/rpi-bare-metal-ai/blob/${D.sha}/zero/${s.f}#L${first}-L${last}`;
 $('where').textContent='Line'+(s.l.length==1&&first==last?' ':'s ')+s.l.map(([a,b])=>a==b?a:a+'\u2013'+b).join(', ');
 const pre=$('src');
 pre.innerHTML='<div>'+paint(s.f).map((t,i)=>`<span class="ln${s.l.some(([a,b])=>i+1>=a&&i+1<=b)?' on':''}"><i>${i+1}</i>${t||' '}</span>`).join('')+'</div>';
 const on=pre.querySelectorAll('.on'),top=on[0].offsetTop,span=on[on.length-1].offsetTop+20-top;
 pre.scrollTop=top-Math.max(24,(pre.clientHeight-span)/2);pre.scrollLeft=0;
 drawPanel(s);
}
function go(n){const S=J[j].steps;if(n<0){if(!j)return;j--;k=J[j].steps.length-1}else if(n>=S.length){if(j==J.length-1)return;j++;k=0}else k=n;show()}
$('tabs').innerHTML=J.map((x,i)=>`<button data-i="${i}">${esc(x.n)}<small>${esc(x.s)}</small></button>`).join('');
$('tabs').onclick=e=>{const b=e.target.closest('button');if(b){j=+b.dataset.i;k=0;show();try{history.replaceState(null,'','#'+J[j].id)}catch{}}};
$('list').onclick=e=>{const b=e.target.closest('button');if(b){k=+b.dataset.i;show(true)}};
$('prev').onclick=()=>go(k-1);$('next').onclick=()=>go(k+1);
function grow(what){
 const now=$('grid').dataset.big;
 if(!what||what==now)delete $('grid').dataset.big;else $('grid').dataset.big=what;
 for(const b of document.querySelectorAll('.grow')){const on=b.dataset.for==$('grid').dataset.big;b.textContent=on?'Shrink':'Expand';b.setAttribute('aria-label',(on?'Shrink':'Expand')+(b.dataset.for=='code'?' the code':' the screen'))}
 show();
 if($('grid').dataset.big)$('tool').scrollIntoView();
}
for(const b of document.querySelectorAll('.grow'))b.onclick=()=>grow(b.dataset.for);
addEventListener('keydown',e=>{if(e.key=='Escape'&&$('grid').dataset.big)grow();if(e.target.matches('input,pre')||e.metaKey||e.ctrlKey||e.altKey)return;if(e.key=='ArrowRight'){go(k+1);e.preventDefault()}if(e.key=='ArrowLeft'){go(k-1);e.preventDefault()}});
const route=()=>{const i=J.findIndex(x=>'#'+x.id==location.hash);if(i>=0){j=i;k=0}show()};
addEventListener('hashchange',route);

