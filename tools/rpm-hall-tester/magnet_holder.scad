// Magnet holder for 5 mm round shaft, split clamp hub, M3 clamp screw
// Magnet: 14 x 1.82 mm disc, sits in a face pocket offset from center
// Open in OpenSCAD, press F6 to render, then File > Export > Export as STL
$fn = 96;

shaft_d      = 5.0;
bore_d       = shaft_d + 0.15;  // print clearance, clamp closes the gap
disc_d       = 42;
disc_t       = 4;
mag_d        = 14.3;            // 14 mm + clearance
mag_t        = 2.0;             // 1.82 mm + clearance
mag_offset   = 11;              // center of magnet from shaft center
hub_d        = 14;
hub_h        = 10;              // above the disc
slit_w       = 1.2;
screw_d      = 3.4;             // M3 clearance
nut_w        = 5.7;             // M3 nut across flats + clearance
head_d       = 6.0;

total_h = disc_t + hub_h;
screw_z = disc_t + hub_h/2;

difference() {
  union() {
    cylinder(d = disc_d, h = disc_t);
    cylinder(d = hub_d,  h = total_h);
    // clamp ears for the screw
    translate([-5, 0, disc_t]) cube([10, hub_d/2 + 4, hub_h]);
  }
  // shaft bore
  translate([0, 0, -1]) cylinder(d = bore_d, h = total_h + 2);
  // clamp slit through the hub and ears
  translate([-slit_w/2, 0, disc_t]) cube([slit_w, hub_d, hub_h + 1]);
  // M3 screw across the slit
  translate([-10, hub_d/2 + 1, screw_z]) rotate([0, 90, 0]) cylinder(d = screw_d, h = 20);
  // screw head counterbore
  translate([2.5, hub_d/2 + 1, screw_z]) rotate([0, 90, 0]) cylinder(d = head_d, h = 10);
  // nut trap
  translate([-2.5 - 10, hub_d/2 + 1, screw_z]) rotate([0, 90, 0]) rotate([0,0,30]) cylinder(d = nut_w / cos(30), h = 10, $fn = 6);
  // magnet pocket, open on the bottom face (sensor side)
  translate([0, -mag_offset, -0.01]) cylinder(d = mag_d, h = mag_t);
  // balance pocket opposite the magnet
  translate([0, mag_offset, -0.01]) cylinder(d = mag_d, h = mag_t);
}
