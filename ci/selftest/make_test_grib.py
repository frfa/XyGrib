# Small synthetic GRIB2 (Europe, 0.5 deg, 3 steps): MSL pressure, 2 m
# temperature, 10 m wind. Only used to make XyGrib load a file at startup.
import sys
import numpy as np
import eccodes as ec

out = open(sys.argv[1], 'wb')
lat = np.arange(70, 34.9, -0.5); lon = np.arange(-15, 35.01, 0.5)
LON, LAT = np.meshgrid(lon, lat)
fields = [  # shortName, typeOfLevel, level, generator
    ('prmsl', 'meanSea', 0, lambda t: 101300 + 1500*np.sin(np.radians(LON*3 + t*10))*np.cos(np.radians(LAT*2))),
    ('2t', 'heightAboveGround', 2, lambda t: 288 - (LAT-35)*0.6 + 2*np.sin(np.radians(LON*4 + t*15))),
    ('10u', 'heightAboveGround', 10, lambda t: 8*np.cos(np.radians(LAT*4 + t*10))),
    ('10v', 'heightAboveGround', 10, lambda t: 6*np.sin(np.radians(LON*4 - t*10))),
    ('2d', 'heightAboveGround', 2, lambda t: 283 - (LAT-35)*0.6 + 2*np.cos(np.radians(LON*3 + t*15))),
    ('tcc', 'surface', 0, lambda t: np.clip(0.5 + 0.5*np.sin(np.radians(LON*5 + LAT*3 + t*20)), 0, 1)),   # ECMWF: fraction
    ('ptype', 'surface', 0, lambda t: np.choose((np.floor((LON + 15 + t) / 5) % 6).astype(int), [0, 1, 3, 5, 6, 8]).astype(float)),
]
for step in (0, 3, 6):
    for name, ltype, lev, f in fields:
        h = ec.codes_grib_new_from_samples('regular_ll_sfc_grib2')
        for k, v in [('centre', 'ecmf'), ('dataDate', 20261201), ('dataTime', 0),
                     ('Ni', lon.size), ('Nj', lat.size),
                     ('latitudeOfFirstGridPointInDegrees', 70.0), ('longitudeOfFirstGridPointInDegrees', -15.0),
                     ('latitudeOfLastGridPointInDegrees', 35.0), ('longitudeOfLastGridPointInDegrees', 35.0),
                     ('iDirectionIncrementInDegrees', 0.5), ('jDirectionIncrementInDegrees', 0.5),
                     ('shortName', name), ('typeOfLevel', ltype), ('level', lev), ('step', step),
                     ('packingType', 'grid_simple'), ('bitsPerValue', 12)]:
            ec.codes_set(h, k, v)
        ec.codes_set_values(h, f(step).astype(float).ravel())
        ec.codes_write(h, out)
        ec.codes_release(h)
out.close()
