document.write('<p id="never2">x<\/p>');
log('deferred e.js: never2=' + !!document.getElementById('never2') + ' tail=' + !!document.getElementById('tail') + ' ' + document.readyState);
