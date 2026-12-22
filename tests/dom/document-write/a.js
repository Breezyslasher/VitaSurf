log('a.js runs, after=' + !!document.getElementById('after-a') + ', me=' + (document.currentScript && document.currentScript.id));
document.write('<i id="from-a">written by a.js<\/i>');
log('a.js wrote: ' + document.getElementById('from-a').previousElementSibling.id + ' before it, after=' + !!document.getElementById('after-a'));
