"""Writes UI/logo.rml: the Folio wordmark and icon as one Folio document, drawn the way the site's marquee draws
them (Bungee, red over a stepped black shade, on backlit yellow). bake.sh bakes it into the plugin icons and the press kit."""
DEPTH = 22   # shade steps

def extruded(cls, text, step):
    shades = ''.join('<div class="shade" style="left: %ddp; top: %ddp;" data-noloc>%s</div>' % (i * step, i * step, text)
                     for i in range(DEPTH, 0, -1))
    return '<div class="%s">%s<div class="face" data-noloc>%s</div></div>' % (cls, shades, text)

doc = '''<rml>
<head>
	<meta name="folio-interactive" content="false"/>
	<link type="text/rcss" href="/folio/folio.rcss"/>
	<style>
body { background-color: #00000000; font-family: Bungee; }
.mark { position: relative; display: inline-block; }
.shade, .face { white-space: nowrap; line-height: 1; }
.shade { position: absolute; left: 0; top: 0; }
.face { position: relative; }
.shade { color: #111114; }
.face { color: #e1251b; }

/* The wordmark alone, for laying over anything. */
#wordmark { position: absolute; left: 40dp; top: 40dp; width: 1010dp; height: 300dp; }
#wordmark .mark { font-size: 280dp; letter-spacing: -3dp; }

/* The marquee: backlit yellow in a black frame, as on the site. */
#band { position: absolute; left: 40dp; top: 420dp; width: 1400dp; height: 520dp; border-radius: 20dp;
	background-color: #0b0b0d; padding: 14dp; box-sizing: border-box; }
#band .glass { position: relative; display: flex; justify-content: center; align-items: center; width: 100%%; height: 100%%; border-radius: 10dp; background-color: #f8c21c; border: 3dp #3a3a40; overflow: hidden; }
#band .light { position: absolute; left: 0; top: 0; width: 100%%; height: 100%%;
	decorator: radial-gradient(circle at 50%% 40%%, #fff7d6, #fff7d600 62%%); }
#band .mark { font-size: 280dp; letter-spacing: -3dp; margin-left: -22dp; margin-top: -10dp; }

/* The icon: an F on a square of the same marquee. */
#icon { position: absolute; left: 1500dp; top: 40dp; width: 512dp; height: 512dp; border-radius: 96dp;
	background-color: #0b0b0d; padding: 22dp; box-sizing: border-box; }
#icon .glass { position: relative; display: flex; justify-content: center; align-items: center; width: 100%%; height: 100%%; border-radius: 76dp; background-color: #f8c21c; border: 4dp #3a3a40; overflow: hidden; }
#icon .light { position: absolute; left: 0; top: 0; width: 100%%; height: 100%%;
	decorator: radial-gradient(circle at 45%% 35%%, #fff7d6, #fff7d600 66%%); }
#icon .mark { font-size: 380dp; margin-left: -28dp; margin-top: -12dp; }
	</style>
</head>
<body>
<div id="wordmark">%s</div>
<div id="band"><div class="glass"><div class="light"></div>%s</div></div>
<div id="icon"><div class="glass"><div class="light"></div>%s</div></div>
</body>
</rml>
''' % (extruded('mark', 'FOLIO', 1), extruded('mark', 'FOLIO', 1), extruded('mark', 'F', 1.3))
open("UI/logo.rml", "w", encoding="utf-8").write(doc)
