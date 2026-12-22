log('b.js runs, tail=' + !!document.getElementById('tail'));
document.write('<script src="document-write/c.js"><\/script><b id="b-tail"><\/b>');
log('b.js after writing c.js: b-tail=' + !!document.getElementById('b-tail') + ' cRan=' + !!window.cRan);
document.write('<b id="b-tail2"><\/b>');
